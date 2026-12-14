#pragma once

// TERRAIN RUN ARCADE, loading cutscenes (Docs/GroundTruth/ARCADE_CUTSCENES.md): the scripted camera path of a place's flyover clip. Plain C++, header-only, no Unreal types;
// tested in GroundTruthTests/Test_ArcadeFlyover.cpp. The capture tool (Look/GTFlyoverCaptureSubsystem.*, -GTFlyover=<place id>) flies this path frame by frame.
//
// The path is authored on the ground track (metres east and north of the place's start point) with a height ABOVE THE GROUND at each waypoint. The ground itself is sampled at run
// time from the picture's own tiles, so the camera skims the real surface whatever the data says: ProfileHeights() turns the sampled ground into a camera height that is never
// under the ground, looks a little ahead and behind (a ridge ahead lifts the camera before it arrives) and is smooth.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace GTArcade
{
	namespace Flyover
	{
		struct FWaypoint
		{
			double EastM;
			double NorthM;
			double AglM;     // camera height above the (filtered) ground here
		};

		/** The camera looks at (E,N,H) with weight 1 between T1 and T2 (shares of the clip), swinging in from T0 and out to T3 (smooth steps); T3 <= T2 holds to the end. */
		struct FAim
		{
			double T0, T1, T2, T3;
			double EastM, NorthM, HeightM;
		};

		struct FSpec
		{
			const char* PlaceId = "";
			double OriginLatDeg = 0.0;
			double OriginLonDeg = 0.0;
			double OriginHeightM = 0.0;    // ellipsoidal metres of the georeference origin (the place's start ground)
			double DurationS = 20.0;
			double EaseGain = 0.35;        // 0 = constant speed, 1 = a full ease in and out (stands still at both ends)
			double FovDeg = 62.0;
			double AheadM = 700.0;         // while flying the look-at is this far ahead along the track
			double SunMonth = 6.0;         // CesiumSunSky date and local clock time of the light
			double SunDay = 21.0;
			double SolarTime = 12.0;
			double TimeZone = 0.0;
			bool bAbsoluteHeights = false; // waypoint AglM is the ellipsoidal height itself (a city: the sampled tiles' ground would be the rooftops), no ground sampling
			// Following a road: the first SnapCount waypoints are moved sideways (at capture time, up to SnapWindowM) onto the street the tiles show under them, and flown AboveStreetM above its surface; the
			// camera then rises by RiseM over the last RiseCount of them (leaving the street for the open air of a park).
			int SnapCount = 0;
			double SnapWindowM = 70.0;
			double AboveStreetM = 40.0;
			double RiseM = 0.0;
			int RiseCount = 6;
			double ClearanceM = 0.0;       // > 0 with absolute heights: the tiles' surface under the track (+- LateralM) is sampled and the camera stays this far above it (rooftops that the hand-placed path misses)
			double LateralM = 120.0;       // how far to each side of the track the ground / surface is sampled
			// Air for a mountain: valley mist (exponential height fog, nothing when FogDensity is 0) lying up to FogTopM (ellipsoidal metres), and world-anchored volumetric clouds (frozen) from CloudBottomKm (ellipsoidal altitude) to +CloudHeightKm (0 = none).
			double FogDensity = 0.0;
			double FogFalloff = 0.2;
			double FogTopM = 0.0;
			double FogMaxOpacity = 0.6;
			double CloudBottomKm = 0.0;
			double CloudHeightKm = 1.0;
			bool bClosed = false;          // the track is a closed circuit: it wraps from the last waypoint to the first, constant speed, no ease, so the clip loops with no seam
			double LookDownGain = 0.04;    // the look-at is this fraction of AheadM lower than the camera (the downward pitch)
			double BankGain = 0.0;         // roll in radians per radian/second of turn rate (0 = the camera stays level)
			double BankMaxRad = 0.5;
			int AimCount = 0;
			FAim Aims[3] = {};
			int WaypointCount = 0;
			FWaypoint Waypoints[40] = {};
		};

		inline void SetWaypoints(FSpec& R, const FWaypoint* W, int N)
		{
			R.WaypointCount = N;
			for (int I = 0; I < N; ++I) { R.Waypoints[I] = W[I]; }
		}

		/** MATTERHORN (-GTFlyover=matterhorn), one continuous shot at first light that the loading clip loops by dissolving its last 3 s over its first 3 s (ARCADE_CUTSCENES.md section 9). It opens on the
		 *  classic wide view (the pyramid centred, the Zermatt valley in front, 4.5 km away), flies towards the peak and arcs once round its north and west faces (the peak held in frame), swings over to the
		 *  Dent d'Herens and the ridges beyond, then pulls away to the south-west and turns back to the peak: it ends on another wide view of the whole pyramid, so the dissolve into the opening is between two
		 *  wide frames of the same mountain. Mist lies in the valleys and thin clouds drift between the summits. */
		inline FSpec MatterhornBase(const char* Id, double Duration)
		{
			FSpec R;
			R.PlaceId = Id; R.OriginLatDeg = 46.0030; R.OriginLonDeg = 7.7310; R.OriginHeightM = 1892.0; R.DurationS = Duration; R.FovDeg = 62.0; R.AheadM = 700.0; R.EaseGain = 0.5;
			R.SunMonth = 6.0; R.SunDay = 21.0; R.SolarTime = 6.1; R.TimeZone = 2.0;
			return R;
		}

		inline const FSpec& Matterhorn()
		{
			static const FSpec S = []
			{
				FSpec R = MatterhornBase("matterhorn", 36.0);
				R.AimCount = 3;
				R.Aims[0] = { 0.0, 0.0, 0.50, 0.64, -5610.0, -2970.0, 4200.0 };   // the summit (45.9763 N, 7.6586 E; 4478 m + the geoid's 50 m), held from the opening round the faces
				R.Aims[1] = { 0.52, 0.72, 0.76, 0.84, -9370.0, -4500.0, 3800.0 };   // the Dent d'Herens (4171 m)
				R.Aims[2] = { 0.78, 0.90, 1.0, 1.0, -5610.0, -2970.0, 4200.0 };     // and back to the peak, wide, to close the loop
				const FWaypoint W[] = { { -1500.0, -1200.0, 215.0 }, { -2104.0, -1169.0, 228.0 }, { -2705.0, -1117.0, 243.0 }, { -3302.0, -1018.0, 263.0 }, { -3898.0, -918.0, 290.0 }, { -4494.0, -823.0, 323.0 }, { -5098.0, -803.0, 367.0 }, { -5700.0, -850.0, 420.0 },
					{ -6176.0, -1167.0, 436.0 }, { -6623.0, -1523.0, 451.0 }, { -6990.0, -1961.0, 461.0 }, { -7320.0, -2428.0, 471.0 }, { -7627.0, -2910.0, 480.0 }, { -7919.0, -3402.0, 489.0 }, { -8200.0, -3900.0, 500.0 },
					{ -8777.0, -4176.0, 505.0 }, { -9354.0, -4452.0, 510.0 }, { -9931.0, -4728.0, 520.0 }, { -10508.0, -5004.0, 530.0 } };
				SetWaypoints(R, W, 19);
				R.FogDensity = 0.012; R.FogFalloff = 0.9; R.FogTopM = 2900.0; R.FogMaxOpacity = 0.55;
				R.CloudBottomKm = 2.6; R.CloudHeightKm = 1.4;   // among and below the peaks (the camera flies above them), real thickness
				return R;
			}();
			return S;
		}

		/** NEW YORK: origin 40.70 N 74.00 W, ENU metres from it, ellipsoidal heights (the street is about -25). */
		inline FSpec NewYorkBase(const char* Id, double Duration)
		{
			FSpec R;
			R.PlaceId = Id; R.OriginLatDeg = 40.7000; R.OriginLonDeg = -74.0000; R.OriginHeightM = -30.0; R.DurationS = Duration; R.FovDeg = 75.0; R.AheadM = 160.0; R.BankMaxRad = 0.12;
			R.SunMonth = 10.0; R.SunDay = 15.0; R.SolarTime = 14.5; R.TimeZone = -4.0;
			R.bAbsoluteHeights = true;
			return R;
		}

		/** NEW YORK, a loop (-GTFlyover=new_york): a closed circuit over Midtown that starts at Times Square heading north up 7th Avenue to Central Park South (59th Street, the park on the left), east
		 *  to 5th Avenue, south down 5th Avenue (the Empire State Building ahead, over the skyline), west along 38th Street and back up to Times Square. Constant speed and a constant pitch (about 8 degrees
		 *  down, the horizon in the upper third); it ends exactly where it begins (position, heading, speed, light), so the loading clip can repeat with no seam. The heights are worked out at capture
		 *  time from the tiles' surface (ClearanceM above the highest roof within 25 m, looked ahead and smoothed), so the camera never meets a building. */
		inline const FSpec& NewYork()
		{
			static const FSpec S = []
			{
				FSpec R = NewYorkBase("new_york", 40.0);
				R.bClosed = true;
				R.AheadM = 260.0;
				R.EaseGain = 0.0;
				R.LookDownGain = 0.14;   // tan(8 degrees), applied to the distance to the look-at point itself, so the pitch stays put in the turns too
				R.BankGain = 0.6;
				R.BankMaxRad = 0.06;
				R.ClearanceM = 35.0;
				const FWaypoint W[] = { { 1206.0, 6442.0, 200.0 }, { 1266.0, 6551.0, 200.0 }, { 1327.0, 6660.0, 200.0 }, { 1387.0, 6769.0, 200.0 }, { 1448.0, 6878.0, 200.0 }, { 1508.0, 6987.0, 200.0 }, { 1569.0, 7096.0, 200.0 }, { 1629.0, 7205.0, 200.0 }, { 1690.0, 7314.0, 200.0 }, { 1793.0, 7375.0, 200.0 }, { 1908.0, 7334.0, 200.0 }, { 2017.0, 7273.0, 200.0 }, { 2126.0, 7212.0, 200.0 }, { 2184.0, 7107.0, 200.0 }, { 2140.0, 6992.0, 200.0 }, { 2080.0, 6883.0, 200.0 }, { 2019.0, 6774.0, 200.0 }, { 1959.0, 6665.0, 200.0 }, { 1898.0, 6556.0, 200.0 }, { 1838.0, 6447.0, 200.0 }, { 1778.0, 6338.0, 200.0 }, { 1717.0, 6229.0, 200.0 }, { 1657.0, 6120.0, 200.0 }, { 1596.0, 6011.0, 200.0 }, { 1536.0, 5902.0, 200.0 }, { 1475.0, 5793.0, 200.0 }, { 1372.0, 5732.0, 200.0 }, { 1256.0, 5773.0, 200.0 }, { 1147.0, 5834.0, 200.0 }, { 1039.0, 5895.0, 200.0 }, { 981.0, 6000.0, 200.0 }, { 1025.0, 6115.0, 200.0 }, { 1085.0, 6224.0, 200.0 }, { 1146.0, 6333.0, 200.0 } };
				SetWaypoints(R, W, 34);
				return R;
			}();
			return S;
		}

		/** The spec for a place id of the capture tool, or nullptr. */
		inline const FSpec* SpecFor(const std::string& Id)
		{
			if (Id == "matterhorn") { return &Matterhorn(); }
			if (Id == "new_york") { return &NewYork(); }
			return nullptr;
		}

		inline double Clamp01(double X) { return X < 0.0 ? 0.0 : (X > 1.0 ? 1.0 : X); }
		inline double SmoothStep(double X) { X = Clamp01(X); return X * X * (3.0 - 2.0 * X); }

		/** Progress along the track (0..1) at time T of a clip of Duration seconds: a gentle ease in and out, never a standstill (the speed at the ends is about half the middle's). */
		inline double Progress(double T, double Duration, double Gain = 0.35)
		{
			const double U = Clamp01(T / Duration);
			return (1.0 - Gain) * U + Gain * (0.5 - 0.5 * std::cos(3.14159265358979323846 * U));
		}

		struct FTrackPoint { double EastM; double NorthM; double AglM; };

		/** Catmull-Rom through the waypoints; U in 0..1 spans the whole track. */
		inline FTrackPoint Track(const FSpec& S, double U)
		{
			const int N = S.WaypointCount;
			int I;
			double F;
			if (S.bClosed)
			{
				const double X = (U - std::floor(U)) * N;
				I = std::min(static_cast<int>(X), N - 1);
				F = X - I;
			}
			else
			{
				const double X = Clamp01(U) * (N - 1);
				I = std::min(static_cast<int>(X), N - 2);
				F = X - I;
			}
			auto P = [&](int K) -> const FWaypoint& { return S.bClosed ? S.Waypoints[((K % N) + N) % N] : S.Waypoints[std::max(0, std::min(N - 1, K))]; };
			auto CR = [&](double A, double B, double C, double D) { return 0.5 * ((2.0 * B) + (-A + C) * F + (2.0 * A - 5.0 * B + 4.0 * C - D) * F * F + (-A + 3.0 * B - 3.0 * C + D) * F * F * F); };
			FTrackPoint R;
			R.EastM = CR(P(I - 1).EastM, P(I).EastM, P(I + 1).EastM, P(I + 2).EastM);
			R.NorthM = CR(P(I - 1).NorthM, P(I).NorthM, P(I + 1).NorthM, P(I + 2).NorthM);
			R.AglM = CR(P(I - 1).AglM, P(I).AglM, P(I + 1).AglM, P(I + 2).AglM);
			return R;
		}

		/** Length of the track in metres (summed over 400 steps; a rough figure for the speed). */
		inline double TrackLengthM(const FSpec& S)
		{
			double L = 0.0;
			FTrackPoint Prev = Track(S, 0.0);
			for (int I = 1; I <= 400; ++I)
			{
				const FTrackPoint P = Track(S, I / 400.0);
				L += std::hypot(P.EastM - Prev.EastM, P.NorthM - Prev.NorthM);
				Prev = P;
			}
			return L;
		}

		/**
		 * A ground profile along the track to a camera height. GroundM holds the highest ground found across the track (and a little to each side) at Count points evenly spaced in U; BackM
		 * and AheadM are the distances (metres along the track) the maximum looks behind and ahead; SmoothM then averages the result over that distance, so the camera never follows a
		 * tree or a house. The result is never lower than the input ground.
		 */
		inline std::vector<double> ProfileHeights(const std::vector<double>& GroundM, double StepM, double BackM, double AheadM, double SmoothM)
		{
			const int N = static_cast<int>(GroundM.size());
			std::vector<double> Max(N), Out(N);
			const int Back = std::max(0, static_cast<int>(std::ceil(BackM / StepM)));
			const int Ahead = std::max(0, static_cast<int>(std::ceil(AheadM / StepM)));
			for (int I = 0; I < N; ++I)
			{
				double M = GroundM[I];
				for (int K = std::max(0, I - Back); K <= std::min(N - 1, I + Ahead); ++K) { M = std::max(M, GroundM[K]); }
				Max[I] = M;
			}
			const int Half = std::max(0, static_cast<int>(std::ceil(SmoothM / StepM)));
			for (int I = 0; I < N; ++I)
			{
				double Sum = 0.0;
				int Count = 0;
				for (int K = std::max(0, I - Half); K <= std::min(N - 1, I + Half); ++K) { Sum += Max[K]; ++Count; }
				Out[I] = std::max(Sum / Count, GroundM[I]);
			}
			// The mean of a maximum can dip under a neighbour's ground right at a peak: lift to the ground and one more smoothing pass would undo it again, so the lift is final.
			for (int I = 0; I < N; ++I) { Out[I] = std::max(Out[I], GroundM[I]); }
			return Out;
		}

		/** Linear lookup in a profile of Count points evenly spaced in U. */
		inline double Sample(const std::vector<double>& Profile, double U)
		{
			if (Profile.empty()) { return 0.0; }
			const double X = Clamp01(U) * static_cast<double>(Profile.size() - 1);
			const int I = std::min(static_cast<int>(X), static_cast<int>(Profile.size()) - 2 < 0 ? 0 : static_cast<int>(Profile.size()) - 2);
			const int J = std::min(I + 1, static_cast<int>(Profile.size()) - 1);
			return Profile[I] + (Profile[J] - Profile[I]) * (X - I);
		}

		/** The street under each snapped waypoint: given, per waypoint, the surface heights (ellipsoidal metres) sampled at lateral offsets -Window, -Window+Step ... +Window across the path, move the
		 *  waypoint sideways to the middle of the open (street-level) band nearest the path and set its height to the street plus AboveStreetM; the offsets and heights are then smoothed (1-2-1). */
		inline void SnapToStreet(FSpec& S, const std::vector<std::vector<double>>& Surface, double StepM)
		{
			const int N = std::min(S.SnapCount, S.WaypointCount);
			std::vector<double> Off(N, 0.0), Street(N, 0.0);
			for (int I = 0; I < N; ++I)
			{
				const std::vector<double>& H = Surface[I];
				const int K = static_cast<int>(H.size());
				const int Mid = K / 2;
				std::vector<double> Sorted(H);
				std::sort(Sorted.begin(), Sorted.end());
				const double Low = Sorted[std::min(K - 1, K / 8)];   // the street's level: the low end of the cross-section
				std::vector<bool> Open(K);
				for (int J = 0; J < K; ++J) { Open[J] = H[J] <= Low + 7.0; }
				double BestC = 0.0, BestD = 1e9, BestH = Low;
				for (int J = 0; J < K;)
				{
					if (!Open[J]) { ++J; continue; }
					int E = J;
					while (E + 1 < K && Open[E + 1]) { ++E; }
					if (E - J + 1 >= 3)
					{
						const double C = 0.5 * (J + E - 2 * Mid) * StepM;
						if (std::fabs(C) < BestD) { BestD = std::fabs(C); BestC = C; double Sum = 0.0; for (int T = J; T <= E; ++T) { Sum += H[T]; } BestH = Sum / (E - J + 1); }
					}
					J = E + 1;
				}
				Off[I] = BestC;
				Street[I] = BestH;
			}
			std::vector<double> O2(Off), H2(Street);
			for (int Pass = 0; Pass < 2; ++Pass)
			{
				for (int I = 0; I < N; ++I)
				{
					const int A = std::max(0, I - 1), B = std::min(N - 1, I + 1);
					O2[I] = 0.25 * Off[A] + 0.5 * Off[I] + 0.25 * Off[B];
					H2[I] = 0.25 * Street[A] + 0.5 * Street[I] + 0.25 * Street[B];
				}
				Off = O2; Street = H2;
			}
			std::vector<FWaypoint> Old(S.Waypoints, S.Waypoints + S.WaypointCount);
			for (int I = 0; I < N; ++I)
			{
				const FWaypoint& P0 = Old[std::max(0, I - 1)];
				const FWaypoint& P1 = Old[std::min(S.WaypointCount - 1, I + 1)];
				double Dx = P1.EastM - P0.EastM, Dn = P1.NorthM - P0.NorthM;
				const double D = std::max(1e-6, std::hypot(Dx, Dn));
				Dx /= D; Dn /= D;
				S.Waypoints[I].EastM = Old[I].EastM + Dn * Off[I];       // lateral offsets are measured to the right of the direction of travel
				S.Waypoints[I].NorthM = Old[I].NorthM - Dx * Off[I];
				double Rise = 0.0;
				if (S.RiseM > 0.0 && S.RiseCount > 0) { Rise = S.RiseM * SmoothStep((I - (N - S.RiseCount)) / static_cast<double>(S.RiseCount)); }
				S.Waypoints[I].AglM = Street[I] + S.AboveStreetM + Rise;
			}
		}

		/** Heights for a closed track from what the tiles show: NeedM[i] is the highest surface within the camera's reach at station i (stations evenly spaced round the circuit, StationM apart). The
		 *  camera must be above it, so each station takes the highest need within MaxRadiusM (looking ahead and behind: it starts rising before the building), then a moving average over AvgRadiusM
		 *  (smaller than the max radius, so the average never drops under a need). Circular. */
		inline std::vector<double> CoverHeights(const std::vector<double>& NeedM, double StationM, double MaxRadiusM, double AvgRadiusM)
		{
			const int N = static_cast<int>(NeedM.size());
			std::vector<double> Mx(N), Out(N);
			const int Wm = static_cast<int>(std::ceil(MaxRadiusM / StationM)), Wa = static_cast<int>(std::floor(AvgRadiusM / StationM));
			for (int I = 0; I < N; ++I)
			{
				double M = -1.0e9;
				for (int K = -Wm; K <= Wm; ++K) { M = std::max(M, NeedM[((I + K) % N + N) % N]); }
				Mx[I] = M;
			}
			for (int I = 0; I < N; ++I)
			{
				double Sum = 0.0;
				for (int K = -Wa; K <= Wa; ++K) { Sum += Mx[((I + K) % N + N) % N]; }
				Out[I] = Sum / (2 * Wa + 1);
			}
			return Out;
		}

		/** Sets a closed spec's waypoint heights from station heights (evenly spaced in U round the circuit; linear, circular). */
		inline void ApplyStationHeights(FSpec& S, const std::vector<double>& H)
		{
			const int M = static_cast<int>(H.size());
			for (int I = 0; I < S.WaypointCount; ++I)
			{
				const double X = static_cast<double>(I) / S.WaypointCount * M;
				const int A = static_cast<int>(std::floor(X)) % M;
				const double F = X - std::floor(X);
				S.Waypoints[I].AglM = H[A] * (1.0 - F) + H[(A + 1) % M] * F;
			}
		}

		struct FPose
		{
			double EastM, NorthM, HeightM;        // camera, ellipsoidal height
			double AimEastM, AimNorthM, AimHeightM;
			double RollRad = 0.0;                 // bank about the viewing direction (positive = right wing down)
		};

		inline double AheadHeading(const FSpec& S, double T)
		{
			const double U0 = S.bClosed ? (T - 0.1) / S.DurationS : Progress(std::max(0.0, T - 0.1), S.DurationS, S.EaseGain);
			const double U1 = S.bClosed ? (T + 0.1) / S.DurationS : Progress(std::min(S.DurationS, T + 0.1), S.DurationS, S.EaseGain);
			const FTrackPoint A = Track(S, U0), B = Track(S, U1);
			return std::atan2(B.EastM - A.EastM, B.NorthM - A.NorthM);
		}

		/** The camera and its look-at at time T, given the ground profile (ellipsoidal metres, the same points as Sample(); unused with absolute heights). */
		inline FPose PoseAt(const FSpec& S, const std::vector<double>& Profile, double T)
		{
			const double U = S.bClosed ? T / S.DurationS : Progress(T, S.DurationS, S.EaseGain);
			const FTrackPoint P = Track(S, U);
			FPose R;
			R.EastM = P.EastM;
			R.NorthM = P.NorthM;
			R.HeightM = S.bAbsoluteHeights ? P.AglM : Sample(Profile, U) + P.AglM;
			if (S.bAbsoluteHeights && S.ClearanceM > 0.0 && !Profile.empty()) { R.HeightM = std::max(R.HeightM, Sample(Profile, U) + S.ClearanceM); }
			// Ahead along the track (the track's own end holds), level with the camera, then the swings to the aim points.
			const double Len = std::max(1.0, TrackLengthM(S));
			const FTrackPoint A = Track(S, S.bClosed ? U + S.AheadM / Len : std::min(1.0, U + S.AheadM / Len));
			double AheadE = A.EastM, AheadN = A.NorthM;
			if (!S.bClosed && U + S.AheadM / Len > 1.0)
			{
				const double Over = (U + S.AheadM / Len - 1.0) * Len;
				const FTrackPoint B = Track(S, 0.99);
				const FTrackPoint C = Track(S, 1.0);
				const double Dx = C.EastM - B.EastM, Dn = C.NorthM - B.NorthM, D = std::max(1e-6, std::hypot(Dx, Dn));
				AheadE += Dx / D * Over;
				AheadN += Dn / D * Over;
			}
			const double AheadH = R.HeightM - S.LookDownGain * (S.bClosed ? std::hypot(AheadE - R.EastM, AheadN - R.NorthM) : S.AheadM);
			R.AimEastM = AheadE; R.AimNorthM = AheadN; R.AimHeightM = AheadH;
			const double Share = T / S.DurationS;
			for (int I = 0; I < S.AimCount; ++I)
			{
				const FAim& M = S.Aims[I];
				const double In = M.T1 > M.T0 ? SmoothStep((Share - M.T0) / (M.T1 - M.T0)) : (Share >= M.T0 ? 1.0 : 0.0);
				const double Out = M.T3 > M.T2 ? 1.0 - SmoothStep((Share - M.T2) / (M.T3 - M.T2)) : 1.0;
				const double W = In * Out;
				R.AimEastM += (M.EastM - R.AimEastM) * W;
				R.AimNorthM += (M.NorthM - R.AimNorthM) * W;
				R.AimHeightM += (M.HeightM - R.AimHeightM) * W;
			}
			if (S.BankGain > 0.0)
			{
				const double T1 = S.bClosed ? T + 0.4 : std::min(S.DurationS, T + 0.4), T0 = S.bClosed ? T - 0.4 : std::max(0.0, T - 0.4);
				double Dh = AheadHeading(S, T1) - AheadHeading(S, T0);
				const double Pi = 3.14159265358979323846;
				while (Dh > Pi) { Dh -= 2.0 * Pi; }
				while (Dh < -Pi) { Dh += 2.0 * Pi; }
				const double Rate = Dh / std::max(1e-6, T1 - T0);   // heading change, clockwise (east of north) positive
				R.RollRad = std::max(-S.BankMaxRad, std::min(S.BankMaxRad, S.BankGain * Rate));
			}
			return R;
		}
	}
}
