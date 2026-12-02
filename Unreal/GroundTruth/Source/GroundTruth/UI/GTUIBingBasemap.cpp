#include "UI/GTUIBingBasemap.h"

#include <atomic>
#include <cmath>

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "GroundTruth.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Radar/GTHeightGridIO.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UI/GTBingTiles.h"
#include "UI/GTUILogos.h"
#include "Flow/GTFlowSnapshot.h"

namespace
{
	constexpr int32 kIonBingAerialAssetId = 2;   // Cesium ion "Bing Maps Aerial" (asset 4 is Roads)
	constexpr int32 kOutputLongSidePx = 1536;
	constexpr int32 kMinLevel = 10;
	constexpr int32 kMaxLevel = 18;
	constexpr int32 kMaxTiles = 100;
	// [Gemini GEM-UI] Cap concurrent Bing tile HTTP requests so basemap downloads don't saturate Wi-Fi / Cesium 3D Tiles streaming.
	constexpr int32 kMaxConcurrentTileRequests = 6;
	constexpr float kRequestTimeoutSeconds = 25.0f;
	constexpr uint32 kNoTileColour = 0xFF10181Fu;   // BGRA of a dark slate where a tile is missing
}

struct FGTBingBasemapService::FJob
{
	FString MissionId;
	FGTEnuFrame Frame;
	double MinE = 0.0, MaxE = 0.0, MinN = 0.0, MaxN = 0.0;
	double MinLat = 0.0, MaxLat = 0.0, MinLon = 0.0, MaxLon = 0.0, CentreLat = 0.0, CentreLon = 0.0;
	int32 Level = 0;
	int32 Width = 0, Height = 0;
	// Bing resource (from the metadata).
	FString ImageUrl;
	TArray<FString> Subdomains;
	FString Credit, CreditFull;
	// Tile download (game thread only).
	GTBing::FTileRange Range;
	TArray<FIntPoint> TileQueue;
	int32 NextTileIndex = 0;
	int32 InFlight = 0;
	int32 Pending = 0;
	TMap<uint64, TArray<uint8>> Tiles;   // compressed JPEG bytes by (y << 32 | x)
	// Result (worker writes Pixels, then publishes State).
	TArray<uint8> Pixels;
	std::atomic<int32> State{0};   // 0 working, 1 done, 2 failed, 3 delivered
};

namespace
{
	using FJob = FGTBingBasemapService::FJob;

	uint64 TileKey(int32 X, int32 Y) { return (static_cast<uint64>(static_cast<uint32>(Y)) << 32) | static_cast<uint32>(X); }

	void Fail(const TSharedPtr<FJob>& Job, const TCHAR* Why)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTUI Bing basemap (%s): %s. The map keeps its baked or vector-only look."), *Job->MissionId, Why);
		Job->State.store(2);
	}

	FString ReadIonToken()
	{
		FString Token = FPlatformMisc::GetEnvironmentVariable(TEXT("CESIUM_ION_TOKEN"));
		Token.TrimStartAndEndInline();
		if (Token.IsEmpty())
		{
			FFileHelper::LoadFileToString(Token, *FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("Private/cesium_ion_token.txt")));
			Token.TrimStartAndEndInline();
		}
		return Token;
	}

	TSharedPtr<FJsonObject> ParseJson(const FHttpResponsePtr& Response, bool bOk)
	{
		if (!bOk || !Response.IsValid() || Response->GetResponseCode() != 200) { return nullptr; }
		TSharedPtr<FJsonObject> Json;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Json) ? Json : nullptr;
	}

	/** Compose the output image from the downloaded tiles on a worker thread, then publish. */
	void Compose(const TSharedPtr<FJob>& Job)
	{
		IImageWrapperModule& Module = FModuleManager::GetModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		TMap<uint64, TArray<uint8>> Raw;   // decoded BGRA 256 x 256
		for (const TPair<uint64, TArray<uint8>>& Tile : Job->Tiles)
		{
			TSharedPtr<IImageWrapper> Wrapper = Module.CreateImageWrapper(EImageFormat::JPEG);
			TArray<uint8> Bgra;
			if (Wrapper.IsValid() && Wrapper->SetCompressed(Tile.Value.GetData(), Tile.Value.Num()) && Wrapper->GetWidth() == GTBing::kTilePx && Wrapper->GetHeight() == GTBing::kTilePx
				&& Wrapper->GetRaw(ERGBFormat::BGRA, 8, Bgra) && Bgra.Num() == GTBing::kTilePx * GTBing::kTilePx * 4)
			{
				Raw.Add(Tile.Key, MoveTemp(Bgra));
			}
		}
		Job->Tiles.Reset();
		if (Raw.Num() == 0) { Job->State.store(2); return; }

		const int32 L = Job->Level;
		auto Texel = [&](int64 Px, int64 Py, float Out[3]) -> bool
		{
			const TArray<uint8>* Tile = Raw.Find(TileKey(static_cast<int32>(Px / GTBing::kTilePx), static_cast<int32>(Py / GTBing::kTilePx)));
			if (!Tile) { return false; }
			const uint8* P = Tile->GetData() + (((Py % GTBing::kTilePx) * GTBing::kTilePx) + (Px % GTBing::kTilePx)) * 4;
			Out[0] = P[0]; Out[1] = P[1]; Out[2] = P[2];
			return true;
		};
		const int64 WorldPx = static_cast<int64>(GTBing::kTilePx) << L;
		Job->Pixels.SetNumUninitialized(Job->Width * Job->Height * 4);
		uint8* Dst = Job->Pixels.GetData();
		for (int32 J = 0; J < Job->Height; ++J)
		{
			const double N = Job->MaxN - (J + 0.5) / Job->Height * (Job->MaxN - Job->MinN);
			for (int32 I = 0; I < Job->Width; ++I)
			{
				const double E = Job->MinE + (I + 0.5) / Job->Width * (Job->MaxE - Job->MinE);
				double Lat = 0.0, Lon = 0.0;
				Job->Frame.CoreToLatLon(E, N, Job->Frame.GetHeightM(), Lat, Lon);
				const double Fx = GTBing::PixelX(Lon, L) - 0.5, Fy = GTBing::PixelY(Lat, L) - 0.5;
				const int64 X0 = static_cast<int64>(std::floor(Fx)), Y0 = static_cast<int64>(std::floor(Fy));
				const float Tx = static_cast<float>(Fx - X0), Ty = static_cast<float>(Fy - Y0);
				float Acc[3] = {0, 0, 0};
				float Weight = 0.0f;
				for (int32 K = 0; K < 4; ++K)
				{
					const int64 Sx = X0 + (K & 1), Sy = Y0 + (K >> 1);
					if (Sx < 0 || Sy < 0 || Sx >= WorldPx || Sy >= WorldPx) { continue; }
					float C[3];
					if (!Texel(Sx, Sy, C)) { continue; }
					const float W = ((K & 1) ? Tx : 1.0f - Tx) * ((K >> 1) ? Ty : 1.0f - Ty);
					Acc[0] += C[0] * W; Acc[1] += C[1] * W; Acc[2] += C[2] * W; Weight += W;
				}
				uint8* Out = Dst + (static_cast<int64>(J) * Job->Width + I) * 4;
				if (Weight > 1e-4f)
				{
					Out[0] = static_cast<uint8>(FMath::Clamp(Acc[0] / Weight + 0.5f, 0.0f, 255.0f));
					Out[1] = static_cast<uint8>(FMath::Clamp(Acc[1] / Weight + 0.5f, 0.0f, 255.0f));
					Out[2] = static_cast<uint8>(FMath::Clamp(Acc[2] / Weight + 0.5f, 0.0f, 255.0f));
				}
				else
				{
					Out[0] = kNoTileColour & 0xFF; Out[1] = (kNoTileColour >> 8) & 0xFF; Out[2] = (kNoTileColour >> 16) & 0xFF;
				}
				Out[3] = 255;
			}
		}
		Job->State.store(1);
	}

	// [Gemini GEM-UI] Queue-draining tile fetcher bounded to kMaxConcurrentTileRequests in flight at once.
	void PumpTileQueue(const TSharedPtr<FJob>& Job)
	{
		while (Job->InFlight < kMaxConcurrentTileRequests && Job->NextTileIndex < Job->TileQueue.Num())
		{
			const FIntPoint TileCoord = Job->TileQueue[Job->NextTileIndex++];
			const int32 X = TileCoord.X;
			const int32 Y = TileCoord.Y;
			FString Url = Job->ImageUrl;
			Url.ReplaceInline(TEXT("{quadkey}"), *FString(UTF8_TO_TCHAR(GTBing::QuadKey(X, Y, Job->Level).c_str())));
			Url.ReplaceInline(TEXT("{subdomain}"), *Job->Subdomains[(X + Y) % Job->Subdomains.Num()]);
			Url.ReplaceInline(TEXT("{culture}"), TEXT("en-US"));
			TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
			Req->SetURL(Url);
			Req->SetVerb(TEXT("GET"));
			Req->SetTimeout(kRequestTimeoutSeconds);
			++Job->InFlight;
			Req->OnProcessRequestComplete().BindLambda([Job, X, Y](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
			{
				if (bOk && Response.IsValid() && Response->GetResponseCode() == 200 && Response->GetContent().Num() > 0)
				{
					Job->Tiles.Add(TileKey(X, Y), Response->GetContent());
				}
				--Job->InFlight;
				if (--Job->Pending == 0)
				{
					if (Job->Tiles.Num() == 0) { Fail(Job, TEXT("no tile could be downloaded")); return; }
					if (Job->Tiles.Num() < Job->Range.Count()) { UE_LOG(LogGroundTruth, Warning, TEXT("GTUI Bing basemap (%s): %d of %d tiles downloaded."), *Job->MissionId, Job->Tiles.Num(), Job->Range.Count()); }
					Async(EAsyncExecution::ThreadPool, [Job]() { Compose(Job); });
					return;
				}
				PumpTileQueue(Job);
			});
			Req->ProcessRequest();
		}
	}

	void FetchTiles(const TSharedPtr<FJob>& Job)
	{
		Job->TileQueue.Reset();
		Job->NextTileIndex = 0;
		Job->InFlight = 0;
		Job->Pending = Job->Range.Count();
		if (Job->Pending <= 0)
		{
			Fail(Job, TEXT("empty tile range"));
			return;
		}
		Job->TileQueue.Reserve(Job->Pending);
		for (int32 Y = Job->Range.MinY; Y <= Job->Range.MaxY; ++Y)
		{
			for (int32 X = Job->Range.MinX; X <= Job->Range.MaxX; ++X)
			{
				Job->TileQueue.Add(FIntPoint(X, Y));
			}
		}
		PumpTileQueue(Job);
	}

	void FetchMetadata(const TSharedPtr<FJob>& Job, const FString& BaseUrl, const FString& Key, const FString& MapStyle)
	{
		const FString Url = BaseUrl.TrimEnd().LeftChop(BaseUrl.EndsWith(TEXT("/")) ? 1 : 0) + TEXT("/REST/v1/Imagery/Metadata/") + MapStyle + TEXT("?incl=ImageryProviders&uriScheme=https&key=") + Key;
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
		Req->SetURL(Url);
		Req->SetVerb(TEXT("GET"));
		Req->SetTimeout(kRequestTimeoutSeconds);
		Req->OnProcessRequestComplete().BindLambda([Job](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
		{
			const TSharedPtr<FJsonObject> Json = ParseJson(Response, bOk);
			const TArray<TSharedPtr<FJsonValue>>* Sets = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Resources = nullptr;
			if (!Json.IsValid() || !Json->TryGetArrayField(TEXT("resourceSets"), Sets) || Sets->Num() == 0 || !(*Sets)[0]->AsObject()->TryGetArrayField(TEXT("resources"), Resources) || Resources->Num() == 0)
			{
				Fail(Job, TEXT("Bing metadata unavailable")); return;
			}
			const TSharedPtr<FJsonObject> Res = (*Resources)[0]->AsObject();
			Job->ImageUrl = Res->GetStringField(TEXT("imageUrl"));
			const TArray<TSharedPtr<FJsonValue>>* Subs = nullptr;
			if (Res->TryGetArrayField(TEXT("imageUrlSubdomains"), Subs)) { for (const TSharedPtr<FJsonValue>& S : *Subs) { Job->Subdomains.Add(S->AsString()); } }
			if (Job->Subdomains.Num() == 0) { Job->Subdomains.Add(TEXT("t0")); }
			if (Job->ImageUrl.IsEmpty()) { Fail(Job, TEXT("Bing metadata has no tile URL")); return; }
			int32 ZoomMax = kMaxLevel;
			Res->TryGetNumberField(TEXT("zoomMax"), ZoomMax);
			const int32 MaxLevel = FMath::Min(kMaxLevel, ZoomMax);
			const double Mpp = FMath::Max(Job->MaxE - Job->MinE, Job->MaxN - Job->MinN) / kOutputLongSidePx;
			Job->Level = GTBing::ChooseLevel(Job->CentreLat, Mpp, Job->MinLon, Job->MaxLon, Job->MinLat, Job->MaxLat, kMinLevel, MaxLevel, kMaxTiles);
			Job->Range = GTBing::TilesCovering(Job->MinLon, Job->MaxLon, Job->MinLat, Job->MaxLat, Job->Level);
			// Providers that cover the map at this level, for the credit (Bing terms: show the data suppliers).
			TArray<FString> Suppliers;
			const TArray<TSharedPtr<FJsonValue>>* Providers = nullptr;
			if (Res->TryGetArrayField(TEXT("imageryProviders"), Providers))
			{
				for (const TSharedPtr<FJsonValue>& PV : *Providers)
				{
					const TSharedPtr<FJsonObject> P = PV->AsObject();
					const TArray<TSharedPtr<FJsonValue>>* Areas = nullptr;
					if (!P.IsValid() || !P->TryGetArrayField(TEXT("coverageAreas"), Areas)) { continue; }
					for (const TSharedPtr<FJsonValue>& AV : *Areas)
					{
						const TSharedPtr<FJsonObject> A = AV->AsObject();
						const TArray<TSharedPtr<FJsonValue>>* Box = nullptr;
						int32 ZMin = 0, ZMax = 99;
						A->TryGetNumberField(TEXT("zoomMin"), ZMin); A->TryGetNumberField(TEXT("zoomMax"), ZMax);
						if (!A->TryGetArrayField(TEXT("bbox"), Box) || Box->Num() < 4 || Job->Level < ZMin || Job->Level > ZMax) { continue; }
						const double S = (*Box)[0]->AsNumber(), W = (*Box)[1]->AsNumber(), N = (*Box)[2]->AsNumber(), E = (*Box)[3]->AsNumber();
						if (Job->CentreLat >= S && Job->CentreLat <= N && Job->CentreLon >= W && Job->CentreLon <= E)
						{
							Suppliers.AddUnique(P->GetStringField(TEXT("attribution")));
							break;
						}
					}
				}
			}
			Job->Credit = TEXT("Bing Maps © Microsoft");
			Job->CreditFull = TEXT("Imagery: Bing Maps © Microsoft and its data suppliers");
			if (Suppliers.Num() > 0) { Job->CreditFull += TEXT(": ") + FString::Join(Suppliers, TEXT("; ")); }
			Job->CreditFull += TEXT(". Via Cesium ion.");
			FetchTiles(Job);
		});
		Req->ProcessRequest();
	}
}

FGTBingBasemapService& FGTBingBasemapService::Get()
{
	static FGTBingBasemapService Instance;
	return Instance;
}

void FGTBingBasemapService::Request(const FGTMissionBrief& Mission)
{
	if (!Mission.bValid || !Mission.bHasGeoFrame || Mission.MapMaxEastM <= Mission.MapMinEastM || Mission.MapMaxNorthM <= Mission.MapMinNorthM) { return; }
	const FString Id = FString(UTF8_TO_TCHAR(Mission.MissionId.c_str()));
	if (Started.Contains(Id)) { return; }
	Started.Add(Id);
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("ImageWrapper"))) { FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper")); }
	FString Token = ReadIonToken();
	TSharedPtr<FJob> Job = MakeShared<FJob>();
	Job->MissionId = Id;
	if (Token.IsEmpty()) { Started.Remove(Id); Fail(Job, TEXT("no Cesium ion token available")); return; }

	Job->Frame.SetOrigin(Mission.FrameLatDeg, Mission.FrameLonDeg, Mission.FrameHeightM);
	Job->MinE = Mission.MapMinEastM; Job->MaxE = Mission.MapMaxEastM; Job->MinN = Mission.MapMinNorthM; Job->MaxN = Mission.MapMaxNorthM;
	Job->MinLat = Job->MinLon = 1e9; Job->MaxLat = Job->MaxLon = -1e9;
	for (int32 K = 0; K < 9; ++K)
	{
		double Lat = 0.0, Lon = 0.0;
		Job->Frame.CoreToLatLon(Job->MinE + (K % 3) * 0.5 * (Job->MaxE - Job->MinE), Job->MinN + (K / 3) * 0.5 * (Job->MaxN - Job->MinN), Job->Frame.GetHeightM(), Lat, Lon);
		Job->MinLat = FMath::Min(Job->MinLat, Lat); Job->MaxLat = FMath::Max(Job->MaxLat, Lat);
		Job->MinLon = FMath::Min(Job->MinLon, Lon); Job->MaxLon = FMath::Max(Job->MaxLon, Lon);
	}
	Job->CentreLat = 0.5 * (Job->MinLat + Job->MaxLat);
	Job->CentreLon = 0.5 * (Job->MinLon + Job->MaxLon);
	const double ExtE = Job->MaxE - Job->MinE, ExtN = Job->MaxN - Job->MinN;
	const double Long = FMath::Max(ExtE, ExtN);
	Job->Width = FMath::Clamp(FMath::RoundToInt(ExtE / Long * kOutputLongSidePx), 64, kOutputLongSidePx);
	Job->Height = FMath::Clamp(FMath::RoundToInt(ExtN / Long * kOutputLongSidePx), 64, kOutputLongSidePx);
	Jobs.Add(Job);

	// Step 1: the ion endpoint of the Bing Aerial asset (the token goes in a header, not the URL, and stays in this scope).
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(FString::Printf(TEXT("https://api.cesium.com/v1/assets/%d/endpoint"), kIonBingAerialAssetId));
	Req->SetVerb(TEXT("GET"));
	Req->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Token);
	Req->SetTimeout(kRequestTimeoutSeconds);
	Req->OnProcessRequestComplete().BindLambda([Job](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		const TSharedPtr<FJsonObject> Json = ParseJson(Response, bOk);
		const TSharedPtr<FJsonObject>* Options = nullptr;
		FString External;
		if (!Json.IsValid() || !Json->TryGetStringField(TEXT("externalType"), External) || External != TEXT("BING") || !Json->TryGetObjectField(TEXT("options"), Options))
		{
			Fail(Job, TEXT("Cesium ion did not return the Bing Maps asset (token, network or asset access)")); return;
		}
		FString Url, Key, Style;
		(*Options)->TryGetStringField(TEXT("url"), Url);
		(*Options)->TryGetStringField(TEXT("key"), Key);
		(*Options)->TryGetStringField(TEXT("mapStyle"), Style);
		if (Url.IsEmpty() || Key.IsEmpty()) { Fail(Job, TEXT("ion Bing options are incomplete")); return; }
		if (Style.IsEmpty()) { Style = TEXT("Aerial"); }
		FetchMetadata(Job, Url, Key, Style);
	});
	Token.Empty();
	Req->ProcessRequest();
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI Bing basemap (%s): fetching via Cesium ion."), *Id);
}

void FGTBingBasemapService::Poll(FGTUILogos& Logos)
{
	for (int32 I = Jobs.Num() - 1; I >= 0; --I)
	{
		FJob& Job = *Jobs[I];
		const int32 State = Job.State.load();
		// [Gemini GEM-UI] Remove failed mission from Started so transient Wi-Fi errors can retry later.
		if (State == 2) { Started.Remove(Job.MissionId); Jobs.RemoveAt(I); continue; }
		if (State != 1) { continue; }
		FGTUIBasemap Map;
		Map.MissionId = Job.MissionId;
		Map.MinEastM = Job.MinE; Map.MaxEastM = Job.MaxE; Map.MinNorthM = Job.MinN; Map.MaxNorthM = Job.MaxN;
		Map.Credit = Job.Credit;
		Map.CreditFull = Job.CreditFull;
		TArray<uint8> Pixels = MoveTemp(Job.Pixels);
		Map.Brush = FSlateDynamicImageBrush::CreateWithImageData(FName(*(TEXT("GTUI_BingBasemap_") + Job.MissionId)), FVector2f(static_cast<float>(Job.Width), static_cast<float>(Job.Height)), Pixels);
		if (Map.IsValid())
		{
			Logos.Basemaps.RemoveAll([&](const FGTUIBasemap& B) { return B.MissionId == Map.MissionId; });
			Logos.Basemaps.Add(MoveTemp(Map));
			UE_LOG(LogGroundTruth, Display, TEXT("GTUI Bing basemap (%s): ready, level %d, %dx%d px."), *Job.MissionId, Job.Level, Job.Width, Job.Height);
		}
		Jobs.RemoveAt(I);
	}
}
