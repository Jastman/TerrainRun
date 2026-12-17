#pragma once

// TARGET ACQUISITION SEQUENCE, v1: the pure state machine (Docs/GroundTruth/ACQUISITION.md). Plain C++, header-only, no Unreal.
//
// At the relay the visitor must enter a UNIQUE 4-input sequence: 4 DISTINCT inputs drawn in random order from the eight buttons or,
// in Arcade, the buttons plus four cardinal directions. Drawn from a seed and never equal to the previous run's. The abstract sequence is
// device-independent; the labels are what differs (pad: A B X Y LB RB LT RT; keyboard: I J K L U O N M by default). Four slots in order
// (Jake, 2026-11-28): each press is judged against the ACTIVE slot only, right or wrong it fills that slot and the next one becomes active; after
// the fourth press the sequence ends with N of 4 correct (partial credit). A press during the preview, once the first tile is showing, ends the
// preview and is judged against slot 1 (it was silently dropped before, so the visitor's next press was judged as slot 1). The window is REAL time: the caller passes the real (undilated) delta, so slow motion can never
// stretch it. Triggers are analog: the input layer turns them into a press with FGTAcqTriggerEdge (hysteresis, one press per pull).
//
// Call order each frame: Tick(RealDt) first, then Press(...) for every mapped press seen this frame. A press is judged at the end-of-frame time,
// so the timing is accurate to one frame.
//
// What this file does NOT do (later steps, see the bottom of ACQUISITION.md): time dilation, the rail camera, UI and audio, the mapping from raw
// devices to EGTAcqInput (the input layer sends mapped button, trigger and cardinal direction presses), the flow step
// between Fly and Scan, and GTScoring (this file computes the acquisition points; the relay award stays with GTScoring).

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <string>

#include "Scoring/GTRunSummary.h"

enum class EGTAcqInput : uint8_t { A, B, X, Y, LB, RB, LT, RT, Up, Down, Left, Right, Count };
inline constexpr int GTAcqSequenceLength = 4; // inputs the visitor enters
inline constexpr int GTAcqButtonPool = static_cast<int>(EGTAcqInput::Up);
inline constexpr int GTAcqMaxPool = static_cast<int>(EGTAcqInput::Count);

/** Four distinct abstract inputs (EGTAcqInput values below the pool size): entry I is the input required at step I. */
using FGTAcqSequence = std::array<uint8_t, 4>;

enum class EGTAcqDevice : uint8_t { Pad, Keyboard };
enum class EGTAcqMode : uint8_t { Random, Fixed };
enum class EGTAcqState : uint8_t { Idle, Armed, Showing, Entering, Success, Failed, Done };
enum class EGTAcqFail : uint8_t { None, WrongInput, Timeout };

// ---------------------------------------------------------------------------------------------------------------------
// Sequence generation: a counter-based hash (never the engine's global random), so a seed reproduces a run exactly.
// ---------------------------------------------------------------------------------------------------------------------

/** True when S is four distinct inputs, all below Pool (4..12). */
inline bool GTAcqIsValidSequence(const FGTAcqSequence& S, int Pool = GTAcqMaxPool)
{
	if (Pool < GTAcqSequenceLength || Pool > GTAcqMaxPool) { return false; }
	bool Seen[GTAcqMaxPool] = {};
	for (const uint8_t V : S)
	{
		if (V >= Pool || Seen[V]) { return false; }
		Seen[V] = true;
	}
	return true;
}

inline uint64_t GTAcqMix(uint64_t X)
{
	X += 0x9E3779B97F4A7C15ull;
	X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ull;
	X = (X ^ (X >> 27)) * 0x94D049BB133111EBull;
	return X ^ (X >> 31);
}

/** The Counter-th selection of the seed's stream: the first four of a hash-driven Fisher-Yates shuffle of the pool 0..Pool-1. */
inline FGTAcqSequence GTAcqSelection(uint64_t Seed, uint32_t Counter, int Pool = GTAcqButtonPool)
{
	const int N = std::min(std::max(Pool, GTAcqSequenceLength), GTAcqMaxPool);
	std::array<uint8_t, GTAcqMaxPool> Deck{};
	for (int I = 0; I < N; ++I) { Deck[static_cast<size_t>(I)] = static_cast<uint8_t>(I); }
	const uint64_t Stride = N <= GTAcqButtonPool ? GTAcqButtonPool : GTAcqMaxPool; // preserve the seed stream for button-only runs
	for (int I = N - 1; I > 0; --I)
	{
		const uint64_t H = GTAcqMix(Seed ^ GTAcqMix(static_cast<uint64_t>(Counter) * Stride + static_cast<uint64_t>(I)));
		std::swap(Deck[static_cast<size_t>(I)], Deck[static_cast<size_t>(H % static_cast<uint64_t>(I + 1))]);
	}
	return FGTAcqSequence{Deck[0], Deck[1], Deck[2], Deck[3]};
}

/** Draws a sequence from the seed's stream, skipping any draw equal to Previous (so a run never repeats the one before it). */
inline FGTAcqSequence GTAcqDraw(uint64_t Seed, const FGTAcqSequence* Previous = nullptr, int Pool = GTAcqButtonPool)
{
	FGTAcqSequence P = GTAcqSelection(Seed, 0, Pool);
	if (!Previous || !GTAcqIsValidSequence(*Previous, Pool)) { return P; }
	for (uint32_t C = 0; C < 64; ++C)
	{
		P = GTAcqSelection(Seed, C, Pool);
		if (P != *Previous) { return P; }
	}
	std::swap(P[0], P[1]); // unreachable in practice; guarantees a different sequence
	return P;
}

/**
 * Turns an analog trigger (0..1) into ONE press per pull: fires when the value rises above PressAt, re-arms only after it falls below ReleaseAt.
 * A trigger held at the moment the prompt goes live therefore does not fire; call Reset() when the sequence arms so a pull that started
 * earlier (the trigger is also a flight input) never counts. Never use a stick for this (the stick-as-Enter bug).
 */
struct FGTAcqTriggerEdge
{
	static constexpr double PressAt = 0.6;
	static constexpr double ReleaseAt = 0.3;

	bool bDown = false;

	/** Call once per frame with the raw trigger value; returns true on the frame the press happens. */
	bool Update(double Value)
	{
		if (bDown) { if (Value < ReleaseAt) { bDown = false; } return false; }
		if (Value > PressAt) { bDown = true; return true; }
		return false;
	}

	/** Treat a trigger that is already past the threshold as down, so it must be released before it can fire. */
	void Reset(double CurrentValue) { bDown = CurrentValue > ReleaseAt; }
};

// ---------------------------------------------------------------------------------------------------------------------
// Config (all of it is data; the defaults are the ACQUISITION.md decisions, entries marked GUESS are not decided).
// ---------------------------------------------------------------------------------------------------------------------

struct FGTAcqConfig
{
	EGTAcqMode Mode = EGTAcqMode::Random;
	FGTAcqSequence FixedSequence = {0, 1, 2, 3}; // used only in Fixed mode (tests, a later per-mission choice)
	int PoolSize = GTAcqButtonPool; // how many abstract inputs a random draw may use, in EGTAcqInput order; 4..12

	double EnterSeconds = 0.5;     // GUESS: the beat for the slow-motion and camera pull-in before the preview
	double ShowSeconds = 1.5;      // the whole sequence shown large before the live prompt
	double WindowSeconds = 6.0;    // REAL time for all four inputs, from the live prompt; 0 = no window
	double PerInputTimeoutSeconds = 0.0; // from each input's own prompt; 0 = none
	double ResultSeconds = 1.6;    // how long the result holds before Done (1.6 s so the four green/red slots and "N of 4" read)

	double TimingWindowSeconds = 1.2;  // an input pressed within this of its prompt earns the timing bonus
	int AcquisitionBonus = 4000;
	int TimingBonusPerInput = 250;
	int PartialPerCorrectInput = 250;  // a failed run scores correct inputs x this

	// What the visitor sees for each abstract input. Only the dedicated directions reuse flight/menu keys.
	// The keyboard has no shoulder or trigger, so U O stand in for LB RB and N M for LT RT (data; Jake may prefer others).
	std::array<std::string, GTAcqMaxPool> PadLabels = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "UP", "DOWN", "LEFT", "RIGHT"};
	std::array<std::string, GTAcqMaxPool> KeyLabels = {"I", "J", "K", "L", "U", "O", "N", "M", "UP", "DOWN", "LEFT", "RIGHT"};
};

/** Keyboard labels that are flight or menu keys and must never be sequence keys (case-insensitive). */
inline bool GTAcqKeyIsReserved(const std::string& Label)
{
	static const char* const Reserved[] = {"W", "A", "S", "D", "Q", "E", "UP", "DOWN", "LEFT", "RIGHT", "SPACE", "SHIFT", "CTRL", "ESC", "ENTER"};
	std::string U = Label;
	std::transform(U.begin(), U.end(), U.begin(), [](unsigned char C) { return static_cast<char>(std::toupper(C)); });
	for (const char* R : Reserved) { if (U == R) { return true; } }
	return false;
}

/** Empty when the config is usable, else a one-line reason. */
inline std::string GTAcqValidate(const FGTAcqConfig& C)
{
	if (C.PoolSize < GTAcqSequenceLength || C.PoolSize > GTAcqMaxPool) { return "pool size must be 4 to 12"; }
	if (C.Mode == EGTAcqMode::Fixed && !GTAcqIsValidSequence(C.FixedSequence, C.PoolSize)) { return "fixed sequence is not 4 distinct inputs inside the pool"; }
	if (C.EnterSeconds < 0.0 || C.ShowSeconds < 0.0 || C.ResultSeconds < 0.0) { return "negative duration"; }
	if (C.WindowSeconds < 0.0 || C.PerInputTimeoutSeconds < 0.0 || C.TimingWindowSeconds < 0.0) { return "negative window"; }
	if (C.AcquisitionBonus < 0 || C.TimingBonusPerInput < 0 || C.PartialPerCorrectInput < 0) { return "negative points"; }
	for (size_t I = 0; I < static_cast<size_t>(C.PoolSize); ++I)
	{
		if (C.PadLabels[I].empty() || C.KeyLabels[I].empty()) { return "empty label"; }
		if (I < GTAcqButtonPool && GTAcqKeyIsReserved(C.KeyLabels[I])) { return "keyboard label is a flight or menu key: " + C.KeyLabels[I]; }
		for (size_t J = I + 1; J < static_cast<size_t>(C.PoolSize); ++J)
		{
			if (C.PadLabels[I] == C.PadLabels[J]) { return "duplicate pad label"; }
			if (C.KeyLabels[I] == C.KeyLabels[J]) { return "duplicate keyboard label"; }
		}
	}
	return std::string();
}

inline const std::string& GTAcqInputLabel(const FGTAcqConfig& C, EGTAcqDevice Device, int AbstractInput)
{
	const size_t I = static_cast<size_t>(AbstractInput < 0 ? 0 : (AbstractInput >= GTAcqMaxPool ? GTAcqMaxPool - 1 : AbstractInput));
	return Device == EGTAcqDevice::Keyboard ? C.KeyLabels[I] : C.PadLabels[I];
}

/** The labels for a whole sequence on a device, in order (the order never changes between devices, only the glyphs). */
inline std::array<std::string, 4> GTAcqSequenceLabels(const FGTAcqConfig& C, EGTAcqDevice Device, const FGTAcqSequence& S)
{
	std::array<std::string, 4> Out;
	for (size_t I = 0; I < 4; ++I) { Out[I] = GTAcqInputLabel(C, Device, S[I]); }
	return Out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Result and snapshot
// ---------------------------------------------------------------------------------------------------------------------

struct FGTAcqResult
{
	bool bFinished = false;     // Success or Failed has happened
	bool bFullSuccess = false;  // all four inputs, in order
	EGTAcqFail Fail = EGTAcqFail::None; // WrongInput: all four pressed, at least one wrong; Timeout: the window ran out first
	int Entered = 0;            // CORRECT inputs (0..4): the partial credit
	int Attempted = 0;          // slots judged so far (0..4), right or wrong; the active slot is this index
	std::array<int8_t, 4> SlotOutcome = {0, 0, 0, 0}; // per slot: 1 right, -1 wrong, 0 not pressed
	int WrongInput = -1;        // the first abstract input pressed wrongly, else -1
	int Points = 0;             // acquisition points only (the relay award is GTScoring's)
	double LiveSeconds = 0.0;   // real seconds in the live phase
	std::array<double, 4> ResponseSeconds = {-1.0, -1.0, -1.0, -1.0}; // per correct input: prompt to press; -1 if never entered

	// Recorded for the track, the ghost replay, the Debrief and the tests (ACQUISITION.md: reproduce the run exactly).
	uint64_t Seed = 0;
	EGTAcqMode Mode = EGTAcqMode::Random;
	EGTAcqDevice Device = EGTAcqDevice::Pad;
	FGTAcqSequence Sequence = {0, 1, 2, 3};
};

struct FGTAcqSnapshot
{
	EGTAcqState State = EGTAcqState::Idle;
	FGTAcqSequence Sequence = {0, 1, 2, 3}; // valid from Armed on
	int Entered = 0;                         // correct inputs so far
	int Attempted = 0;                       // slots judged so far, right or wrong
	std::array<int8_t, 4> SlotOutcome = {0, 0, 0, 0}; // per slot: 1 right, -1 wrong, 0 not pressed
	int Active = -1;                         // index of the slot to press now (Entering only), else -1
	double ShowFraction = 0.0;               // 0..1 through the preview (Showing); 1 after
	double WindowRemaining = 0.0;            // real seconds left in the window (Entering); the full window before; 0 after
	double PerInputRemaining = -1.0;         // real seconds left for the active input; -1 when there is no per-input limit
	bool bFinished = false;
	bool bFullSuccess = false;
};

// ---------------------------------------------------------------------------------------------------------------------
// The machine
// ---------------------------------------------------------------------------------------------------------------------

class FGTAcquisition
{
public:
	void Configure(const FGTAcqConfig& InConfig) { Config = InConfig; }
	const FGTAcqConfig& GetConfig() const { return Config; }

	void Reset()
	{
		State = EGTAcqState::Idle;
		StateTime = 0.0;
		PromptStart = 0.0;
		Result = FGTAcqResult();
		Sequence = {0, 1, 2, 3};
	}

	/** Target radius entered: draws (or takes the fixed) sequence and starts. Only from Idle; returns false otherwise. */
	bool Arm(uint64_t Seed, EGTAcqDevice Device, const FGTAcqSequence* Previous = nullptr)
	{
		if (State != EGTAcqState::Idle) { return false; }
		const int Pool = std::min(std::max(Config.PoolSize, GTAcqSequenceLength), GTAcqMaxPool);
		const bool bFixed = Config.Mode == EGTAcqMode::Fixed && GTAcqIsValidSequence(Config.FixedSequence, Pool);
		Sequence = bFixed ? Config.FixedSequence : GTAcqDraw(Seed, Previous, Pool);
		Result = FGTAcqResult();
		Result.Seed = Seed;
		Result.Mode = bFixed ? EGTAcqMode::Fixed : EGTAcqMode::Random;
		Result.Device = Device;
		Result.Sequence = Sequence;
		State = EGTAcqState::Armed;
		StateTime = 0.0;
		PromptStart = 0.0;
		return true;
	}

	/** Advances REAL time. A large delta runs through every phase it covers. */
	void Tick(double RealDt)
	{
		StateTime += RealDt > 0.0 ? RealDt : 0.0;
		for (bool bMoved = true; bMoved;)
		{
			bMoved = false;
			switch (State)
			{
			case EGTAcqState::Armed:
				if (StateTime >= Config.EnterSeconds) { Enter(EGTAcqState::Showing, StateTime - Config.EnterSeconds); bMoved = true; }
				break;
			case EGTAcqState::Showing:
				if (StateTime >= Config.ShowSeconds) { Enter(EGTAcqState::Entering, StateTime - Config.ShowSeconds); PromptStart = 0.0; bMoved = true; }
				break;
			case EGTAcqState::Entering:
			{
				const bool bWindowOver = Config.WindowSeconds > 0.0 && StateTime >= Config.WindowSeconds;
				const bool bInputOver = Config.PerInputTimeoutSeconds > 0.0 && StateTime - PromptStart >= Config.PerInputTimeoutSeconds;
				if (bWindowOver || bInputOver)
				{
					const double End = bWindowOver ? Config.WindowSeconds : PromptStart + Config.PerInputTimeoutSeconds;
					Finish(false, EGTAcqFail::Timeout, -1, End, StateTime - End);
					bMoved = true;
				}
				break;
			}
			case EGTAcqState::Success:
			case EGTAcqState::Failed:
				if (StateTime >= Config.ResultSeconds) { Enter(EGTAcqState::Done, StateTime - Config.ResultSeconds); bMoved = true; }
				break;
			default:
				break;
			}
		}
	}

	/** A mapped press, judged against the active slot only; right or wrong, the next slot becomes active. Ignored while armed (no tile is showing)
	 *  and after the end. During the preview, once the first tile is showing, a press ends the preview (all four tiles show) and counts for slot 1. */
	void Press(EGTAcqInput Input)
	{
		if (static_cast<int>(Input) >= Config.PoolSize) { return; } // not an input this run uses: not a mistake, just not a sequence key
		if (State == EGTAcqState::Showing && StateTime > 0.0) { Enter(EGTAcqState::Entering, 0.0); PromptStart = 0.0; }
		if (State != EGTAcqState::Entering) { return; }
		const int Idx = Result.Attempted;
		if (Idx >= GTAcqSequenceLength) { return; }
		const bool bRight = static_cast<uint8_t>(Input) == Sequence[static_cast<size_t>(Idx)];
		Result.SlotOutcome[static_cast<size_t>(Idx)] = bRight ? 1 : -1;
		if (bRight)
		{
			Result.ResponseSeconds[static_cast<size_t>(Idx)] = StateTime - PromptStart;
			++Result.Entered;
		}
		else if (Result.WrongInput < 0)
		{
			Result.WrongInput = static_cast<int>(Input);
		}
		PromptStart = StateTime;
		++Result.Attempted;
		if (Result.Attempted >= GTAcqSequenceLength)
		{
			const bool bAll = Result.Entered >= GTAcqSequenceLength;
			Finish(bAll, bAll ? EGTAcqFail::None : EGTAcqFail::WrongInput, Result.WrongInput, StateTime, 0.0);
		}
	}

	EGTAcqState GetState() const { return State; }
	bool IsFinished() const { return State == EGTAcqState::Success || State == EGTAcqState::Failed || State == EGTAcqState::Done; }
	bool IsDone() const { return State == EGTAcqState::Done; }
	const FGTAcqSequence& GetSequence() const { return Sequence; }
	const FGTAcqResult& GetResult() const { return Result; }

	FGTAcqSnapshot Snapshot() const
	{
		FGTAcqSnapshot S;
		S.State = State;
		S.Sequence = Sequence;
		S.Entered = Result.Entered;
		S.Attempted = Result.Attempted;
		S.SlotOutcome = Result.SlotOutcome;
		S.bFinished = Result.bFinished;
		S.bFullSuccess = Result.bFullSuccess;
		if (State == EGTAcqState::Showing) { S.ShowFraction = Config.ShowSeconds > 0.0 ? std::min(1.0, StateTime / Config.ShowSeconds) : 1.0; }
		else if (State == EGTAcqState::Entering || IsFinished()) { S.ShowFraction = 1.0; }
		if (State == EGTAcqState::Entering)
		{
			S.Active = Result.Attempted;
			S.WindowRemaining = Config.WindowSeconds > 0.0 ? std::max(0.0, Config.WindowSeconds - StateTime) : 0.0;
			if (Config.PerInputTimeoutSeconds > 0.0) { S.PerInputRemaining = std::max(0.0, Config.PerInputTimeoutSeconds - (StateTime - PromptStart)); }
		}
		else if (State == EGTAcqState::Armed || State == EGTAcqState::Showing)
		{
			S.WindowRemaining = Config.WindowSeconds;
		}
		return S;
	}

private:
	void Enter(EGTAcqState New, double Carry)
	{
		State = New;
		StateTime = Carry > 0.0 ? Carry : 0.0;
	}

	void Finish(bool bSuccess, EGTAcqFail Reason, int Wrong, double LiveEnd, double Carry)
	{
		Result.bFinished = true;
		Result.bFullSuccess = bSuccess;
		Result.Fail = Reason;
		Result.WrongInput = Result.WrongInput >= 0 ? Result.WrongInput : Wrong;
		Result.LiveSeconds = LiveEnd;
		int Points = 0;
		if (bSuccess)
		{
			Points = Config.AcquisitionBonus;
			for (const double R : Result.ResponseSeconds) { if (R >= 0.0 && R <= Config.TimingWindowSeconds) { Points += Config.TimingBonusPerInput; } }
		}
		else
		{
			Points = Result.Entered * Config.PartialPerCorrectInput;
		}
		Result.Points = Points;
		Enter(bSuccess ? EGTAcqState::Success : EGTAcqState::Failed, Carry);
	}

	FGTAcqConfig Config;
	EGTAcqState State = EGTAcqState::Idle;
	double StateTime = 0.0;   // real seconds in the current state (Entering: since the live prompt)
	double PromptStart = 0.0; // StateTime when the active input's prompt began (Entering)
	FGTAcqSequence Sequence = {0, 1, 2, 3};
	FGTAcqResult Result;
};

/** Copies a flow's acquisition into the run summary (the host calls this when the run ends or the acquisition finishes, before scoring and saving the track).
 *  Not attempted (the run never reached the relay) leaves the fields at zero so the relay pays in full. */
inline void GTApplyAcquisition(FGTRunSummary& Summary, const FGTAcqResult& Result, bool bAttempted)
{
	Summary.bAcquisitionAttempted = bAttempted;
	Summary.bAcquisitionSuccess = bAttempted && Result.bFullSuccess;
	Summary.AcquisitionPoints = bAttempted ? Result.Points : 0;
	Summary.AcquisitionEntered = bAttempted ? Result.Entered : 0;
	Summary.AcquisitionSeed = bAttempted ? Result.Seed : 0;
	Summary.AcquisitionDevice = bAttempted ? static_cast<uint8_t>(Result.Device) : 0;
	Summary.AcquisitionMode = bAttempted ? static_cast<uint8_t>(Result.Mode) : 0;
	Summary.AcquisitionSequence = bAttempted ? Result.Sequence : FGTAcqSequence{0, 1, 2, 3};
}
