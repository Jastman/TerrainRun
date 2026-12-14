// Renders 30 s throttle sweeps of PETREL's propeller sound (old and new) with the game's own synth, writes 16-bit 48 kHz mono WAVs and prints a loudness / spectrum report.
//   idle 0-3 s, ramp to cruise 3-9, cruise 9-15, ramp to full 15-20, full 20-24, back to idle 24-30.
#include "Audio/GTFlightSynth.h"
#include <cstdio>
#include <vector>
#include <string>
#include <complex>
using namespace GTFlightAudio;

static void WriteWav(const std::string& Path, const std::vector<float>& X)
{
	FILE* F = std::fopen(Path.c_str(), "wb");
	if (!F) { std::printf("cannot write %s\n", Path.c_str()); return; }
	const uint32 Bytes = static_cast<uint32>(X.size() * 2), Rate = 48000, Byte = Rate * 2;
	const uint32 Riff = 36 + Bytes, Fmt = 16;
	const std::int16_t Pcm = 1, Ch = 1, Align = 2, Bits = 16;
	std::fwrite("RIFF", 1, 4, F); std::fwrite(&Riff, 4, 1, F); std::fwrite("WAVEfmt ", 1, 8, F); std::fwrite(&Fmt, 4, 1, F);
	std::fwrite(&Pcm, 2, 1, F); std::fwrite(&Ch, 2, 1, F); std::fwrite(&Rate, 4, 1, F); std::fwrite(&Byte, 4, 1, F); std::fwrite(&Align, 2, 1, F); std::fwrite(&Bits, 2, 1, F);
	std::fwrite("data", 1, 4, F); std::fwrite(&Bytes, 4, 1, F);
	for (float V : X) { const std::int16_t S = static_cast<std::int16_t>(std::lround(std::max(-1.0f, std::min(1.0f, V)) * 32767.0f)); std::fwrite(&S, 2, 1, F); }
	std::fclose(F);
}

static double Throttle(double T)
{
	auto Ramp = [](double A, double B, double X) { const double U = std::max(0.0, std::min(1.0, (X - A) / (B - A))); return U * U * (3 - 2 * U); };
	const double Idle = 0.08, Cruise = 0.55, Full = 1.0;
	double P = Idle;
	P += (Cruise - Idle) * Ramp(3, 9, T);
	P += (Full - Cruise) * Ramp(15, 20, T);
	P -= (Full - Idle) * Ramp(24, 30, T);
	return P;
}

static void Analyse(const char* Name, const std::vector<float>& X)
{
	struct Seg { const char* N; int A, B; };
	const Seg Segs[] = {{"idle", 1, 3}, {"cruise", 11, 15}, {"full", 21, 24}, {"idle again", 28, 30}};
	std::printf("== %s ==\n", Name);
	double Peak = 0; for (float V : X) { Peak = std::max(Peak, static_cast<double>(std::fabs(V))); }
	std::printf("  peak %.1f dBFS\n", 20 * std::log10(Peak + 1e-12));
	for (const Seg& S : Segs)
	{
		double E = 0; int N = 0;
		for (int I = S.A * 48000; I < S.B * 48000; ++I) { E += X[I] * X[I]; ++N; }
		const double Rms = std::sqrt(E / N);
		// Band energies from a 16384-point DFT of the middle of the segment (Hann), only bins we need, on a coarse grid.
		const int Len = 16384, Start = ((S.A + S.B) / 2) * 48000 - Len / 2;
		const double Edges[] = {20, 250, 1000, 2000, 4000, 8000, 20000};
		double Band[6] = {}, Total = 0;
		for (int K = 1; K < Len / 2; K += 2)
		{
			std::complex<double> Acc = 0;
			const double W = 2 * 3.14159265358979 * K / Len;
			for (int I = 0; I < Len; I += 2) { const double H = 0.5 - 0.5 * std::cos(2 * 3.14159265358979 * I / Len); Acc += X[Start + I] * H * std::polar(1.0, -W * I); }
			const double Hz = K * 48000.0 / Len, P2 = std::norm(Acc);
			for (int B = 0; B < 6; ++B) { if (Hz >= Edges[B] && Hz < Edges[B + 1]) { Band[B] += P2; } }
			Total += P2;
		}
		std::printf("  %-10s rms %.1f dBFS | share of energy: <250 Hz %.0f%%, 250-1k %.0f%%, 1-2k %.0f%%, 2-4k %.1f%%, 4-8k %.2f%%, >8k %.2f%%\n", S.N, 20 * std::log10(Rms + 1e-12),
			100 * Band[0] / Total, 100 * Band[1] / Total, 100 * Band[2] / Total, 100 * Band[3] / Total, 100 * Band[4] / Total, 100 * Band[5] / Total);
	}
	// The largest sample-to-sample step is a click detector; the loudest change in 20 ms RMS shows steps in level.
	double MaxStep = 0; for (size_t I = 1; I < X.size(); ++I) { MaxStep = std::max(MaxStep, static_cast<double>(std::fabs(X[I] - X[I - 1]))); }
	std::printf("  largest sample step %.3f (clicks if near 1)\n", MaxStep);
}

int main(int Argc, char** Argv)
{
	const std::string Dir = Argc > 1 ? Argv[1] : ".";
	struct Run { EEngine Kind; const char* Name; };
	const Run Runs[] = {{EEngine::PropLegacy, "petrel_old"}, {EEngine::Prop, "petrel_new"}};
	for (const Run& R : Runs)
	{
		FSynth Synth; Synth.Reset(7);
		std::vector<float> Out(30 * 48000);
		const int Block = 480;
		for (int I = 0; I < static_cast<int>(Out.size()); I += Block)
		{
			const double T = static_cast<double>(I) / 48000.0, P = Throttle(T);
			FEngineState E; E.Kind = R.Kind; E.Power = static_cast<float>(P); E.Speed = static_cast<float>(0.15 + 0.7 * P); E.Boost = 0.f; E.Volume = 1.f;
			Synth.SetEngine(E);
			Synth.Render(&Out[I], Block);
		}
		WriteWav(Dir + "/" + R.Name + "_sweep.wav", Out);
		Analyse(R.Name, Out);
	}
	return 0;
}
