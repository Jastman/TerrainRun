#include "Flight/GTRoutePilot.h"

#include <limits>

#include "Scoring/GTRandom.h"

FGTRoutePilot::FGTRoutePilot(const std::vector<FGTRoutePoint>& InRoute, const FGTRoutePilotConfig& InConfig)
	: Route(InRoute), Config(InConfig)
{
	Cumulative.assign(Route.size(), 0.0);
	for (size_t I = 1; I < Route.size(); ++I)
	{
		Cumulative[I] = Cumulative[I - 1] + std::sqrt(GT::Square(Route[I].EastM - Route[I - 1].EastM) + GT::Square(Route[I].NorthM - Route[I - 1].NorthM));
	}
	FGTRandom Random;
	Random.Seed(Config.Seed);
	for (int I = 0; I < 4; ++I)
	{
		Phases[I] = 2.0 * GT::Pi * Random.Uniform();
		Freqs[I] = 0.04 + 0.10 * Random.Uniform();  // Hz
		Amps[I] = 0.4 + 0.6 * Random.Uniform();
	}
}

double FGTRoutePilot::Wander(double T, int Channel) const
{
	// Two sinusoids per channel, amplitudes summing to at most 1.
	const int A = Channel * 2, B = Channel * 2 + 1;
	const double Norm = Amps[A] + Amps[B];
	return (Amps[A] * std::sin(2.0 * GT::Pi * Freqs[A] * T + Phases[A]) + Amps[B] * std::sin(2.0 * GT::Pi * Freqs[B] * T + Phases[B])) / Norm;
}

void FGTRoutePilot::Locate(double East, double North)
{
	// Advance monotonically along the route to the segment closest to the aircraft (never goes backwards).
	if (Route.size() < 2) { return; }
	double Best = 1.e300;
	size_t BestSeg = Segment;
	double BestArc = ProgressM;
	const size_t Last = std::min(Route.size() - 2, Segment + 8);
	for (size_t S = Segment; S <= Last; ++S)
	{
		const double Ax = Route[S].EastM, Ay = Route[S].NorthM;
		const double Bx = Route[S + 1].EastM, By = Route[S + 1].NorthM;
		const double Dx = Bx - Ax, Dy = By - Ay;
		const double Len2 = Dx * Dx + Dy * Dy;
		const double T = Len2 > 1.e-12 ? GT::Clamp(((East - Ax) * Dx + (North - Ay) * Dy) / Len2, 0.0, 1.0) : 0.0;
		const double D2 = GT::Square(Ax + Dx * T - East) + GT::Square(Ay + Dy * T - North);
		if (D2 < Best) { Best = D2; BestSeg = S; BestArc = Cumulative[S] + T * std::sqrt(Len2); }
	}
	Segment = BestSeg;
	ProgressM = std::max(ProgressM, BestArc);
}

double FGTRoutePilot::ArcOf(double East, double North) const
{
	double Best = 1.e300, BestArc = 0.0;
	for (size_t S = 0; S + 1 < Route.size(); ++S)
	{
		const double Ax = Route[S].EastM, Ay = Route[S].NorthM;
		const double Dx = Route[S + 1].EastM - Ax, Dy = Route[S + 1].NorthM - Ay;
		const double Len2 = Dx * Dx + Dy * Dy;
		const double T = Len2 > 1.e-12 ? GT::Clamp(((East - Ax) * Dx + (North - Ay) * Dy) / Len2, 0.0, 1.0) : 0.0;
		const double D2 = GT::Square(Ax + Dx * T - East) + GT::Square(Ay + Dy * T - North);
		if (D2 < Best) { Best = D2; BestArc = Cumulative[S] + T * std::sqrt(Len2); }
	}
	return BestArc;
}

void FGTRoutePilot::PointAt(double Arc, double& E, double& N, double& NormE, double& NormN) const
{
	const double Total = Cumulative.back();
	Arc = GT::Clamp(Arc, 0.0, Total);
	size_t S = 0;
	while (S + 2 < Route.size() && Cumulative[S + 1] < Arc) { ++S; }
	const double Len = Cumulative[S + 1] - Cumulative[S];
	const double T = Len > 1.e-9 ? (Arc - Cumulative[S]) / Len : 0.0;
	const double Dx = Route[S + 1].EastM - Route[S].EastM, Dy = Route[S + 1].NorthM - Route[S].NorthM;
	E = Route[S].EastM + Dx * T;
	N = Route[S].NorthM + Dy * T;
	const double L = std::max(1.e-9, std::sqrt(Dx * Dx + Dy * Dy));
	NormE = Dy / L;   // right-hand normal of the direction of travel (east, north)
	NormN = -Dx / L;
}

FGTPilotInput FGTRoutePilot::GetInput(const FGTFlightRun& Run)
{
	FGTPilotInput In;
	if (Route.size() < 2) { return In; }
	const FGTAircraftSpec& Spec = Run.GetSpec();
	const FGTVec3 P = Run.GetPositionM();
	const double T = Run.GetElapsedSeconds();
	Locate(P.X, P.Y);

	const double Speed = std::max(Run.GetSpeedMps(), Spec.IsFixedWing() ? Spec.MinSpeedMps : 4.0);
	const double Look = std::max(Config.LookaheadMinM, Speed * Config.LookaheadSeconds);
	double Ex, Nx, NormE, NormN;
	PointAt(ProgressM + Look, Ex, Nx, NormE, NormN);
	if (Config.LateralWanderM > 0.0)
	{
		const double Offset = Config.LateralWanderM * Wander(T, 0);
		Ex += NormE * Offset;
		Nx += NormN * Offset;
	}
	// Gates: line up for the next open gate when it is close ahead along the route; aim at its centre, then through it along its forward axis.
	TargetGate = -1;
	double GateAltitude = 0.0;
	if (Config.bFlyGates && !Run.GetGates().empty())
	{
		const std::vector<FGTGate>& Gates = Run.GetGates();
		if (GateArcs.size() != Gates.size())
		{
			GateArcs.clear();
			for (const FGTGate& G : Gates) { GateArcs.push_back(ArcOf(G.CentreM.X, G.CentreM.Y)); }
		}
		const std::vector<EGTGateState>& States = Run.GetGateTracker().GetStates();
		for (size_t I = 0; I < Gates.size() && I < States.size(); ++I)
		{
			if (States[I] != EGTGateState::Open) { continue; }
			const double Ahead = GateArcs[I] - ProgressM;
			if (Ahead < -Gates[I].RadiusM) { continue; }                    // already behind: the tracker will close it
			if (Ahead > Speed * Config.GateLeadSeconds) { break; }           // the next one is not close yet
			const FGTGate& G = Gates[I];
			const double Fx = G.Forward.X, Fy = G.Forward.Y, Fl = std::max(1.e-9, std::hypot(Fx, Fy));
			double AimAcross = 0.0, AimUp = 0.0;
			if (Config.GateAimErrorM > 0.0)
			{
				FGTRandom Aim;
				Aim.Seed(Config.Seed * 7919u + static_cast<uint32_t>(I) * 104729u + 17u);
				const double R = Config.GateAimErrorM * std::sqrt(Aim.Uniform()), A = 2.0 * GT::Pi * Aim.Uniform();
				AimAcross = R * std::cos(A);
				AimUp = R * std::sin(A);
			}
			const double Cx = G.CentreM.X + Fy / Fl * AimAcross, Cy = G.CentreM.Y - Fx / Fl * AimAcross;   // across: to the right of the gate's forward
			const double Dist = std::hypot(Cx - P.X, Cy - P.Y);
			const double Through = std::max(0.0, Look - Dist);                // inside the look-ahead: aim beyond the centre, along the gate
			Ex = Cx + Fx / Fl * Through;
			Nx = Cy + Fy / Fl * Through;
			TargetGate = static_cast<int>(I);
			GateAltitude = G.CentreM.Z + AimUp;
			break;
		}
	}
	const double Bearing = std::atan2(Ex - P.X, Nx - P.Y);

	double SpeedTarget = (Spec.IsFixedWing() ? Spec.CruiseSpeedMps : Spec.MaxSpeedMps) * Config.SpeedFraction;
	if (Config.SpeedWanderFraction > 0.0) { SpeedTarget *= 1.0 + Config.SpeedWanderFraction * Wander(T, 1); }
	if (Spec.IsFixedWing() && SpeedTarget > Spec.CruiseSpeedMps)
	{
		// Above cruise, a sharp turn coming up: back to cruise (see SharpTurnDegrees).
		double E0, N0, NE0, NN0;
		PointAt(ProgressM, E0, N0, NE0, NN0);
		const double Window = Speed * Config.SharpTurnLookSeconds;
		for (double Ahead = 100.0; Ahead <= Window; Ahead += 100.0)
		{
			double E1, N1, NE1, NN1;
			PointAt(ProgressM + Ahead, E1, N1, NE1, NN1);
			const double Turn = std::acos(GT::Clamp(NE0 * NE1 + NN0 * NN1, -1.0, 1.0));
			if (Turn > Config.SharpTurnDegrees * GT::Pi / 180.0) { SpeedTarget = Spec.CruiseSpeedMps; break; }
		}
	}

	if (Spec.IsFixedWing())
	{
		// Close the heading error to the lookahead point over about TurnTauSeconds: the bank for that turn rate, as a stick
		// deflection. The aircraft's own bank limit and roll response pace the actual turn, like a person on the stick.
		const double Error = GT::UnwindRadians(Bearing - Run.GetTrackRadians());
		const double Bank = std::atan(Error / Config.TurnTauSeconds * Speed / GT::Gravity);
		In.Right = Run.GetPilot().StickForBank(Bank, Speed);
		const double Range = Spec.MaxSpeedMps - Spec.MinSpeedMps;
		In.Forward = GT::Clamp(2.0 * (SpeedTarget - Run.GetPilot().SpeedSetpointMps) / Range, -1.0, 1.0);
	}
	else
	{
		const double Error = GT::UnwindRadians(Bearing - Run.GetPilot().HeadingRadians);
		In.Yaw = GT::Clamp(Error * 3.0, -1.0, 1.0);
		// Slow down for sharp turns so the hex can pick its way through; it may hover while it turns.
		const double Align = std::max(0.0, std::cos(std::min(std::fabs(Error), GT::HalfPi)));
		double Pace = Config.SpeedFraction * SpeedTarget;
		if (Config.MultirotorPaceCapMps > 0.0) { Pace = std::min(Pace, Config.MultirotorPaceCapMps); }
		In.Forward = GT::Clamp(Pace / Spec.MaxSpeedMps * Align, 0.0, 1.0);
	}
	// A pilot that knows the ceiling: the lowest floor over the next few seconds of track, minus a margin (infinity without a floor query).
	double CeilingCap = std::numeric_limits<double>::infinity();
	if (Config.Ceiling)
	{
		const FGTVec3 V = Run.GetVelocityMps();
		const double Vh = std::max(1.0, V.Size2D());
		for (int K = 0; K <= 12; ++K)
		{
			const double D = Vh * Config.CeilingLookaheadSeconds * K / 12.0;
			double F = 0.0;
			if (Config.Ceiling->GetFloorHeightM(P.X + V.X / Vh * D, P.Y + V.Y / Vh * D, F)) { CeilingCap = std::min(CeilingCap, F - Config.CeilingMarginM); }
		}
		double Agl = 0.0;
		if (Run.GetAglM(Agl)) { CeilingCap = std::max(CeilingCap, P.Z - Agl + Spec.Assist.MinAglM + 1.0); }
	}
	if (Run.GetAssistMode() == EGTAssistMode::Hug)
	{
		double WantAgl = Config.PreferredAglM;
		double Agl = 0.0;
		if (Run.GetAglM(Agl))
		{
			const double G = P.Z - Agl;
			if (TargetGate >= 0) { WantAgl = GateAltitude - G; }
			if (WantAgl > 0.0 && GT::IsFinite(CeilingCap)) { WantAgl = std::min(WantAgl, CeilingCap - G); }
		}
		if (WantAgl > 0.0) { In.Climb = GT::Clamp((WantAgl - Run.GetAssist().PreferredAglM) * 0.5, -1.0, 1.0); }
	}
	else
	{
		// Guard or Off: the pilot flies the height. The wanted altitude is the gate's centre, or the preferred height above the highest ground
		// over the next HeightLookaheadSeconds of track; the climb stick moves the pilot's altitude hold toward it (half a second to close).
		double Want = std::numeric_limits<double>::quiet_NaN();
		if (TargetGate >= 0) { Want = GateAltitude; }
		else if (Config.PreferredAglM > 0.0)
		{
			double Agl = 0.0;
			if (Run.GetAglM(Agl))
			{
				double Highest = P.Z - Agl;
				const FGTVec3 V = Run.GetVelocityMps();
				const double Vh = std::max(1.0, V.Size2D());
				for (int K = 1; K <= 8; ++K)
				{
					const double D = Vh * Config.HeightLookaheadSeconds * K / 8.0;
					double G = 0.0;
					if (Run.GetGroundAtM(P.X + V.X / Vh * D, P.Y + V.Y / Vh * D, G)) { Highest = std::max(Highest, G); }
				}
				Want = Highest + Config.PreferredAglM;
			}
		}
		if (GT::IsFinite(Want))
		{
			Want = std::min(Want, CeilingCap);
			const double Hold = Spec.IsFixedWing() ? Run.GetPilot().AltitudeTargetM : P.Z;
			const double Error = Want - (Spec.IsFixedWing() ? Hold : P.Z);
			// The stick's full vertical rate (Spec.StickVerticalLimitMps) may grow with the speed for the player; the autopilot asks for the same vertical rates as before.
			const double FullVertical = Spec.IsFixedWing() ? Spec.StickVerticalLimitMps(Run.GetSpeedMps()) : Spec.MaxClimbMps;
			const double ClimbCap = Spec.IsFixedWing() && FullVertical > 0.0 ? std::min(1.0, Spec.AssistClimbMps() / FullVertical) : 1.0;   // the autopilot keeps its old saturation
			In.Climb = GT::Clamp(Spec.IsFixedWing() ? Error / (FullVertical * 0.5) : Error * 0.6, -ClimbCap, ClimbCap);
		}
	}
	return In;
}
