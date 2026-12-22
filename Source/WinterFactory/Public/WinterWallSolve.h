#pragma once

//walls map maths, plain c++ so it can be tested alone

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace WinterWallSolve
{
	//0..250 = open share
	constexpr uint8_t UseCircle = 255;      //the shader's own circle is right here
	constexpr uint8_t WallCell = 254;       //something stands on this surface
	constexpr uint8_t OpenSky = 253;        //open whatever the circle says
	constexpr float FullShare = 250.0f;

	//circle radius from cover height
	constexpr float RadiusPerHeight = 0.7f;
	constexpr float LeastRadius = 150.0f;
	constexpr float MostRadius = 800.0f;
	constexpr float MostStretch = 2.9f;     //most "Cover edge" stretch

	constexpr int Lines = 32;               //search directions
	constexpr float EdgeBackCm = 20.0f;     //back to the edge
	constexpr float WallBackCm = 20.0f;     //back from the wall
	constexpr int RoundCells = 2;           //how far the finished values are mixed

	//tile grid, same numbers in the shader
	constexpr float CellCm = 40.0f;
	constexpr int TileCells = 64;           //25.6 m
	constexpr int SlotCells = TileCells + 2;

	constexpr float TestHeight = 100.0f;    //higher than this is a roof, same in the shader
	constexpr float SurfaceMerge = 10.0f;   //tops this close together are one surface
	constexpr float ReachDown = 350.0f;     //surface reach down, same in the shader
	constexpr float ReachUp = 60.0f;        //or this far above it
	constexpr int MaxLayers = 255;          //head count limit
	constexpr int MaxPages = 8;             //surface pages per tile
	constexpr float HeightStep = 4.0f;      //height step, same in the shader
	constexpr int HighestStep = 65535;
	constexpr int PageTexels = SlotCells * SlotCells;   //one picture
	constexpr float LeastWallHalf = 0.5f * CellCm + 0.5f;   //thin things leave no gap
	constexpr float Nothing = -1.0e9f;
	constexpr uint8_t NoRun = 255;          //no wall line in this cell
	constexpr float RunStep = 8.0f;         //distance steps of a wall line, same in the shader
	constexpr float ThinnestWall = 40.0f;   //half width up to this has a line

	//margin around a tile
	inline int MarginFor(float Stretch)
	{
		return static_cast<int>(std::ceil(MostRadius * Stretch / CellCm)) + RoundCells + 1;
	}

	//standing box from above
	struct FBox
	{
		float X, Y;
		float AlongX, AlongY;
		float HalfAlong, HalfAcross;
		float Bottom, Top;
		bool bStops;
	};

	struct FSpan
	{
		float Bottom, Top;
	};

	//surface or cell head
	struct FTexel
	{
		uint8_t Value, High, Low;
		uint8_t Run = NoRun;                //the wall's line, for a taken surface
	};

	//a wall's line seen from a cell: 5 bits the way it faces, 3 bits how far the cell lies off it
	inline uint8_t RunCode(float FaceX, float FaceY, float Off)
	{
		constexpr float Half = 3.14159265f;
		float Turn = std::atan2(FaceY, FaceX);
		if (Turn < 0.0f)
		{
			Turn += Half;
			Off = -Off;
		}
		int Step = static_cast<int>(Turn / Half * 32.0f + 0.5f);
		if (Step >= 32)
		{
			Step -= 32;
			Off = -Off;
		}
		const int Away = std::clamp(static_cast<int>((Off + 3.5f * RunStep) / RunStep + 0.5f), 0, 7);
		const int Code = Step + 32 * Away;
		return static_cast<uint8_t>(Code == NoRun ? Code - 32 : Code);
	}

	//heads and surfaces of a tile
	struct FTileSurfaces
	{
		float Base = 0.0f;
		std::vector<FTexel> Heads;          //empty = nothing
		std::vector<FTexel> Surfaces;

		//surface pages used
		int Pages() const { return (static_cast<int>(Surfaces.size()) + PageTexels - 1) / PageTexels; }
	};

	//height range of triangles over a point
	inline bool Pierce(const std::vector<float>& Triangles, float X, float Y, float& Bottom, float& Top)
	{
		Bottom = 1.0e9f;
		Top = -1.0e9f;
		for (size_t At = 0; At + 9 <= Triangles.size(); At += 9)
		{
			const float* A = &Triangles[At];
			const float* B = A + 3;
			const float* C = A + 6;
			const float Area = (B[0] - A[0]) * (C[1] - A[1]) - (C[0] - A[0]) * (B[1] - A[1]);
			if (std::fabs(Area) < 1.0e-3f)
			{
				continue;
			}
			const float U = ((X - A[0]) * (C[1] - A[1]) - (C[0] - A[0]) * (Y - A[1])) / Area;
			const float V = ((B[0] - A[0]) * (Y - A[1]) - (X - A[0]) * (B[1] - A[1])) / Area;
			if (U >= -1.0e-4f && V >= -1.0e-4f && U + V <= 1.0001f)
			{
				const float Z = A[2] + U * (B[2] - A[2]) + V * (C[2] - A[2]);
				Bottom = std::min(Bottom, Z);
				Top = std::max(Top, Z);
			}
		}
		return Top >= Bottom;
	}

	//every cell under a rectangle
	template <typename FUse>
	void ForCellsIn(int Cells, float MiddleX, float MiddleY, float AlongX, float AlongY, float HalfAlong, float HalfAcross, float LeastHalf, const FUse& Use)
	{
		const float Thin = HalfAlong < HalfAcross ? HalfAlong : HalfAcross;
		const float Grow = LeastHalf > Thin ? LeastHalf - Thin : 0.0f;
		const float Long = HalfAlong + Grow;
		const float Wide = HalfAcross + Grow;
		const float ReachX = std::fabs(AlongX) * Long + std::fabs(AlongY) * Wide;
		const float ReachY = std::fabs(AlongY) * Long + std::fabs(AlongX) * Wide;
		const int FirstX = std::max(0, static_cast<int>(std::floor((MiddleX - ReachX) / CellCm)));
		const int LastX = std::min(Cells - 1, static_cast<int>(std::floor((MiddleX + ReachX) / CellCm)));
		const int FirstY = std::max(0, static_cast<int>(std::floor((MiddleY - ReachY) / CellCm)));
		const int LastY = std::min(Cells - 1, static_cast<int>(std::floor((MiddleY + ReachY) / CellCm)));
		for (int Y = FirstY; Y <= LastY; ++Y)
		{
			for (int X = FirstX; X <= LastX; ++X)
			{
				const float FromX = (X + 0.5f) * CellCm - MiddleX;
				const float FromY = (Y + 0.5f) * CellCm - MiddleY;
				if (std::fabs(FromX * AlongX + FromY * AlongY) <= Long && std::fabs(FromY * AlongX - FromX * AlongY) <= Wide)
				{
					Use(Y * Cells + X);
				}
			}
		}
	}

	//add all, then finish
	struct FGrid
	{
		struct FRaw
		{
			int Cell;
			float Bottom, Top;
			bool bStops;
			uint8_t Run;                    //RunCode, thin stoppers only
		};

		int Cells;                          //per side
		std::vector<FRaw> Raw;
		std::vector<int> SpanStart, TopStart;
		std::vector<FSpan> Spans;           //filled spans per cell
		std::vector<float> Tops;            //surfaces per cell
		std::vector<float> Highest;         //rain map height per cell
		std::vector<FRaw> Sorted;           //Raw by cell, lowest first
		std::vector<int> RawStart;

		explicit FGrid(int InCells) : Cells(InCells) {}

		//facing across the wall, through (X, Y)
		uint8_t RunIn(int Cell, float X, float Y, float FaceX, float FaceY) const
		{
			const float Off = ((Cell % Cells + 0.5f) * CellCm - X) * FaceX + ((Cell / Cells + 0.5f) * CellCm - Y) * FaceY;
			return RunCode(FaceX, FaceY, Off);
		}

		void Add(const FBox& Box)
		{
			const bool bLong = Box.HalfAlong >= Box.HalfAcross;
			const bool bThin = Box.bStops && (bLong ? Box.HalfAcross : Box.HalfAlong) <= ThinnestWall;
			ForCellsIn(Cells, Box.X, Box.Y, Box.AlongX, Box.AlongY, Box.HalfAlong, Box.HalfAcross, LeastWallHalf, [&](const int Cell)
			{
				const uint8_t Run = bThin ? RunIn(Cell, Box.X, Box.Y, bLong ? -Box.AlongY : Box.AlongX, bLong ? Box.AlongX : Box.AlongY) : NoRun;
				Raw.push_back({ Cell, Box.Bottom, Box.Top, Box.bStops, Run });
			});
		}

		//convex solid as triangles
		void Add(const std::vector<float>& Triangles, bool bStops)
		{
			float LowX = 1.0e9f, LowY = 1.0e9f, HighX = -1.0e9f, HighY = -1.0e9f;
			for (size_t At = 0; At + 3 <= Triangles.size(); At += 3)
			{
				LowX = std::min(LowX, Triangles[At]);
				HighX = std::max(HighX, Triangles[At]);
				LowY = std::min(LowY, Triangles[At + 1]);
				HighY = std::max(HighY, Triangles[At + 1]);
			}
			const int FirstX = std::max(0, static_cast<int>(std::floor(LowX / CellCm)));
			const int LastX = std::min(Cells - 1, static_cast<int>(std::floor(HighX / CellCm)));
			const int FirstY = std::max(0, static_cast<int>(std::floor(LowY / CellCm)));
			const int LastY = std::min(Cells - 1, static_cast<int>(std::floor(HighY / CellCm)));
			const float Aside = 0.5f * CellCm - 1.0f;

			//thin from above: the line through its long side
			float MiddleAtX = 0.0f, MiddleAtY = 0.0f;
			const float Points = static_cast<float>(Triangles.size() / 3);
			for (size_t At = 0; At + 3 <= Triangles.size(); At += 3)
			{
				MiddleAtX += Triangles[At] / Points;
				MiddleAtY += Triangles[At + 1] / Points;
			}
			float XX = 0.0f, XY = 0.0f, YY = 0.0f;
			for (size_t At = 0; At + 3 <= Triangles.size(); At += 3)
			{
				const float DX = Triangles[At] - MiddleAtX, DY = Triangles[At + 1] - MiddleAtY;
				XX += DX * DX;
				XY += DX * DY;
				YY += DY * DY;
			}
			const float Long = 0.5f * std::atan2(2.0f * XY, XX - YY);
			const float FaceX = -std::sin(Long), FaceY = std::cos(Long);
			float Near = 1.0e9f, Far = -1.0e9f;
			for (size_t At = 0; At + 3 <= Triangles.size(); At += 3)
			{
				const float Off = (Triangles[At] - MiddleAtX) * FaceX + (Triangles[At + 1] - MiddleAtY) * FaceY;
				Near = std::min(Near, Off);
				Far = std::max(Far, Off);
			}
			const bool bThin = bStops && Far - Near <= 2.0f * ThinnestWall;
			const float Through = 0.5f * (Near + Far);
			for (int Y = FirstY; Y <= LastY; ++Y)
			{
				for (int X = FirstX; X <= LastX; ++X)
				{
					//avoid triangle edges
					const float MiddleX = (X + 0.5f) * CellCm + 0.137f;
					const float MiddleY = (Y + 0.5f) * CellCm + 0.071f;
					float Bottom, Top;
					if (!Pierce(Triangles, MiddleX, MiddleY, Bottom, Top))
					{
						float LeastZ = 1.0e9f, MostZ = -1.0e9f;
						for (int Side = 0; Side < 9; ++Side)
						{
							float Low, High;
							if (Side != 4 && Pierce(Triangles, MiddleX + (Side % 3 - 1) * Aside, MiddleY + (Side / 3 - 1) * Aside, Low, High))
							{
								LeastZ = std::min(LeastZ, Low);
								MostZ = std::max(MostZ, High);
							}
						}
						if (MostZ < LeastZ)
						{
							continue;
						}
						Bottom = LeastZ;
						Top = MostZ;
					}
					const int Cell = Y * Cells + X;
					const uint8_t Run = bThin ? RunIn(Cell, MiddleAtX + Through * FaceX, MiddleAtY + Through * FaceY, FaceX, FaceY) : NoRun;
					Raw.push_back({ Cell, Bottom, Top, bStops, Run });
				}
			}
		}

		void Finish()
		{
			const int Count = Cells * Cells;
			std::vector<int> Start(Count + 1, 0);
			for (const FRaw& One : Raw)
			{
				++Start[One.Cell + 1];
			}
			for (int Cell = 0; Cell < Count; ++Cell)
			{
				Start[Cell + 1] += Start[Cell];
			}
			Sorted.resize(Raw.size());
			RawStart = Start;
			std::vector<int> Next(Start.begin(), Start.end() - 1);
			for (const FRaw& One : Raw)
			{
				Sorted[Next[One.Cell]++] = One;
			}

			SpanStart.assign(Count + 1, 0);
			TopStart.assign(Count + 1, 0);
			Highest.assign(Count, Nothing);
			Spans.clear();
			Tops.clear();
			std::vector<float> Here;
			for (int Cell = 0; Cell < Count; ++Cell)
			{
				SpanStart[Cell] = static_cast<int>(Spans.size());
				TopStart[Cell] = static_cast<int>(Tops.size());
				const auto First = Sorted.begin() + Start[Cell];
				const auto End = Sorted.begin() + Start[Cell + 1];
				std::sort(First, End, [](const FRaw& A, const FRaw& B) { return A.Bottom < B.Bottom; });
				Here.clear();
				for (auto It = First; It != End; ++It)
				{
					Here.push_back(It->Top);
					if (!It->bStops)
					{
						continue;
					}
					Highest[Cell] = std::max(Highest[Cell], It->Top);
					if (static_cast<int>(Spans.size()) > SpanStart[Cell] && It->Bottom <= Spans.back().Top + 1.0f)
					{
						Spans.back().Top = std::max(Spans.back().Top, It->Top);
					}
					else
					{
						Spans.push_back({ It->Bottom, It->Top });
					}
				}
				std::sort(Here.begin(), Here.end());
				for (size_t At = 0; At < Here.size(); ++At)
				{
					//the highest of tops close together
					if (At + 1 == Here.size() || Here[At + 1] - Here[At] > SurfaceMerge)
					{
						Tops.push_back(Here[At]);
					}
				}
			}
			SpanStart[Count] = static_cast<int>(Spans.size());
			TopStart[Count] = static_cast<int>(Tops.size());
		}

		//something in the way
		bool Walled(int Cell, float Height) const
		{
			const float Test = Height + TestHeight;
			for (int At = SpanStart[Cell]; At < SpanStart[Cell + 1]; ++At)
			{
				//spans lie apart, lowest first
				if (Spans[At].Bottom > Test)
				{
					break;
				}
				if (Spans[At].Top > Test)
				{
					return true;
				}
			}
			return false;
		}

		//line of the thin piece standing on this surface
		uint8_t RunAt(int Cell, float Height) const
		{
			const float Test = Height + TestHeight;
			for (int At = RawStart[Cell]; At < RawStart[Cell + 1]; ++At)
			{
				const FRaw& One = Sorted[At];
				if (One.Run != NoRun && One.Bottom <= Test && One.Top > Test)
				{
					return One.Run;
				}
			}
			return NoRun;
		}

		//roof above
		bool Overhead(int Cell, float Height) const
		{
			return SpanStart[Cell + 1] > SpanStart[Cell] && Spans[SpanStart[Cell + 1] - 1].Bottom > Height + TestHeight;
		}

		//surface to step on, -1 = none
		int Step(int Cell, float Height) const
		{
			for (int At = TopStart[Cell + 1] - 1; At >= TopStart[Cell]; --At)
			{
				if (Tops[At] <= Height + TestHeight)
				{
					return Tops[At] >= Height - TestHeight ? At : -1;
				}
			}
			return -1;
		}
	};

	//what one line from a surface met
	struct FLine
	{
		float Edge = -1.0f;                 //length to the first open sky, -1 = none
		float Wall = -1.0f;                 //length to obstacle, -1 = none
		bool bMisleads = false;             //reaches above the start
		bool bOverhead = false;             //roof along the line
	};

	//walk a line over the surfaces
	inline FLine March(const FGrid& Grid, int X, int Y, float Height, float DirX, float DirY, float Reach, bool bRoofed)
	{
		const int StepX = DirX > 0.0f ? 1 : -1;
		const int StepY = DirY > 0.0f ? 1 : -1;
		const float EveryX = std::fabs(DirX) > 1.0e-6f ? 1.0f / std::fabs(DirX) : 1.0e9f;
		const float EveryY = std::fabs(DirY) > 1.0e-6f ? 1.0f / std::fabs(DirY) : 1.0e9f;
		float NextX = 0.5f * EveryX;
		float NextY = 0.5f * EveryY;
		const float Cells = Reach / CellCm;
		float Here = Height;
		FLine Line;
		for (;;)
		{
			float Length;
			if (NextX < NextY)
			{
				Length = NextX;
				X += StepX;
				NextX += EveryX;
			}
			else
			{
				Length = NextY;
				Y += StepY;
				NextY += EveryY;
			}
			if (Length > Cells || X < 0 || Y < 0 || X >= Grid.Cells || Y >= Grid.Cells)
			{
				return Line;
			}
			const int Cell = Y * Grid.Cells + X;
			const int Surface = Grid.Step(Cell, Here);
			if (Surface >= 0)
			{
				Here = Grid.Tops[Surface];
			}
			const bool bStands = Grid.SpanStart[Cell + 1] > Grid.SpanStart[Cell];   //else no wall, no roof
			if (bStands && Line.Wall < 0.0f && Grid.Walled(Cell, Here))
			{
				Line.Wall = Length * CellCm;
			}
			Line.bMisleads = Line.bMisleads || Line.Wall >= 0.0f || (bStands && Grid.Walled(Cell, Height));
			if (bStands && Grid.Overhead(Cell, Here))
			{
				Line.bOverhead = true;
			}
			else if (Line.Wall < 0.0f && Line.Edge < 0.0f)
			{
				//nothing is seen past what is in the way
				Line.Edge = Length * CellCm;
			}
			//under a roof: past a wall nothing changes; in the open: only these two count
			if (bRoofed ? Line.Wall >= 0.0f : Line.bMisleads && Line.bOverhead)
			{
				return Line;
			}
		}
	}

	//value of one surface
	inline uint8_t SolveSurface(const FGrid& Grid, int X, int Y, float Height, const float (&DirX)[Lines], const float (&DirY)[Lines], float Stretch)
	{
		const int N = Grid.Cells;
		const int Cell = Y * N + X;
		if (Grid.Walled(Cell, Height))
		{
			return WallCell;
		}

		//cover height around
		//sample places, worked out once
		struct FSampleOffsets
		{
			float X[9];
			float Y[9];
			FSampleOffsets()
			{
				for (int Place = 0; Place < 9; ++Place)
				{
					const float Reach = Place == 0 ? 0.0f : 600.0f * std::sqrt((Place - 0.5f) / 8.0f) / CellCm;
					const float Turn = 2.39996323f * (Place - 1);
					X[Place] = Reach * std::cos(Turn);
					Y[Place] = Reach * std::sin(Turn);
				}
			}
		};
		static const FSampleOffsets Offsets;

		float Heights = 0.0f;
		int Found = 0;
		for (int Place = 0; Place < 9; ++Place)
		{
			const int AtX = static_cast<int>(std::floor(X + 0.5f + Offsets.X[Place]));
			const int AtY = static_cast<int>(std::floor(Y + 0.5f + Offsets.Y[Place]));
			if (AtX >= 0 && AtY >= 0 && AtX < N && AtY < N && Grid.Highest[AtY * N + AtX] > Height + TestHeight)
			{
				Heights += Grid.Highest[AtY * N + AtX] - Height;
				++Found;
			}
		}
		const float Radius = Stretch * std::min(std::max(Found ? RadiusPerHeight * Heights / Found : LeastRadius, LeastRadius), MostRadius);

		FLine Seen[Lines];
		float Nearest = 1.0e9f;
		bool bMisleads = false;
		bool bOverhead = false;
		const bool bRoofed = Grid.Overhead(Cell, Height);
		for (int Line = 0; Line < Lines; ++Line)
		{
			Seen[Line] = March(Grid, X, Y, Height, DirX[Line], DirY[Line], Radius, bRoofed);
			bMisleads |= Seen[Line].bMisleads;
			bOverhead |= Seen[Line].bOverhead;
			if (Seen[Line].Edge >= 0.0f && Seen[Line].Edge < Nearest)
			{
				Nearest = Seen[Line].Edge;
			}
			//open surface: the answer is known
			if (!bRoofed && bMisleads && bOverhead)
			{
				return UseCircle;
			}
		}
		//nothing in the way
		if (!bMisleads)
		{
			return UseCircle;
		}
		if (!bRoofed)
		{
			//open sky, higher ground
			return bOverhead ? UseCircle : OpenSky;
		}
		if (Nearest > Radius)
		{
			return 0;
		}

		//0 at the edge, 1 gone
		float Into = 1.0f;
		for (int Line = 0; Line < Lines; ++Line)
		{
			if (Seen[Line].Edge < 0.0f || Seen[Line].Edge > Nearest + CellCm)
			{
				continue;
			}
			const float Beyond = Seen[(Line + Lines / 2) % Lines].Wall;
			const float FromEdge = Seen[Line].Edge > EdgeBackCm ? Seen[Line].Edge - EdgeBackCm : 0.0f;
			const float Length = std::min(Beyond >= 0.0f ? FromEdge + Beyond - WallBackCm : Radius, Radius);
			const float Here = FromEdge < Length ? FromEdge / Length : 1.0f;
			Into = std::min(Into, Here);
		}
		//circle share past a straight edge
		const float Share = (std::acos(Into) - Into * std::sqrt(1.0f - Into * Into)) / 3.14159265f;
		return static_cast<uint8_t>(Share * FullShare + 0.5f);
	}

	//average with neighbours, round the corners
	inline void Round(const FGrid& Grid, int First, int End, std::vector<uint8_t>& Values)
	{
		const int N = Grid.Cells;
		std::vector<uint8_t> From;
		for (int Pass = 0; Pass < 2; ++Pass)
		{
			From = Values;
			const int Along = Pass == 0 ? 1 : N;
			for (int Y = First; Y < End; ++Y)
			{
				for (int X = First; X < End; ++X)
				{
					const int Cell = Y * N + X;
					for (int Own = Grid.TopStart[Cell]; Own < Grid.TopStart[Cell + 1]; ++Own)
					{
						if (From[Own] > FullShare || !Grid.Overhead(Cell, Grid.Tops[Own]))
						{
							continue;
						}
						const int Place = Pass == 0 ? X : Y;
						int Sum = From[Own] * (RoundCells + 1);
						int Weight = RoundCells + 1;
						for (int Side = -1; Side <= 1; Side += 2)
						{
							float Height = Grid.Tops[Own];
							for (int Step = 1; Step <= RoundCells; ++Step)
							{
								if (Place + Side * Step < 0 || Place + Side * Step >= N)
								{
									break;
								}
								const int Next = Cell + Side * Step * Along;
								const int At = Grid.Step(Next, Height);
								Height = At >= 0 ? Grid.Tops[At] : Height;
								const bool bOpen = !Grid.Overhead(Next, Height);
								if (Grid.Walled(Next, Height) || (!bOpen && (At < 0 || From[At] > FullShare)))
								{
									break;
								}
								const int Value = bOpen ? static_cast<int>(0.5f * FullShare) : From[At];
								Sum += Value * (RoundCells + 1 - Step);
								Weight += RoundCells + 1 - Step;
							}
						}
						Values[Own] = static_cast<uint8_t>((Sum + Weight / 2) / Weight);
					}
				}
			}
		}
	}

	//solve one tile
	inline void SolveTile(FGrid& Grid, FTileSurfaces& Out, float Stretch)
	{
		Grid.Finish();
		const int N = Grid.Cells;
		const int Margin = (N - SlotCells) / 2;
		//tile with rim
		const int First = Margin - RoundCells - 1;
		const int End = Margin + SlotCells + RoundCells + 1;

		//does the cover change near
		const int Reach = static_cast<int>(std::ceil(MostRadius * Stretch / CellCm));
		std::vector<float> TempLeast(N * N), TempMost(N * N);
		std::vector<float> Least(N * N), Most(N * N);
		std::vector<int> MinQ(N), MaxQ(N);
		//least and most within reach, each cell visited once
		const auto SlideLine = [&](const float* SrcLeast, const float* SrcMost, float* DstLeast, float* DstMost, int Stride)
		{
			int MinH = 0, MinT = 0;
			int MaxH = 0, MaxT = 0;
			const int InitEnd = std::min(Reach, N);
			for (int K = 0; K < InitEnd; ++K)
			{
				const float VL = SrcLeast[K * Stride];
				const float VM = SrcMost[K * Stride];
				while (MinT > MinH && SrcLeast[MinQ[MinT - 1] * Stride] >= VL) --MinT;
				MinQ[MinT++] = K;
				while (MaxT > MaxH && SrcMost[MaxQ[MaxT - 1] * Stride] <= VM) --MaxT;
				MaxQ[MaxT++] = K;
			}
			for (int P = 0; P < N; ++P)
			{
				const int Add = P + Reach;
				if (Add < N)
				{
					const float VL = SrcLeast[Add * Stride];
					const float VM = SrcMost[Add * Stride];
					while (MinT > MinH && SrcLeast[MinQ[MinT - 1] * Stride] >= VL) --MinT;
					MinQ[MinT++] = Add;
					while (MaxT > MaxH && SrcMost[MaxQ[MaxT - 1] * Stride] <= VM) --MaxT;
					MaxQ[MaxT++] = Add;
				}
				const int Rem = P - Reach;
				while (MinH < MinT && MinQ[MinH] < Rem) ++MinH;
				while (MaxH < MaxT && MaxQ[MaxH] < Rem) ++MaxH;
				DstLeast[P * Stride] = SrcLeast[MinQ[MinH] * Stride];
				DstMost[P * Stride] = SrcMost[MaxQ[MaxH] * Stride];
			}
		};
		for (int Y = 0; Y < N; ++Y)
		{
			SlideLine(Grid.Highest.data() + Y * N, Grid.Highest.data() + Y * N, TempLeast.data() + Y * N, TempMost.data() + Y * N, 1);
		}
		for (int X = 0; X < N; ++X)
		{
			SlideLine(TempLeast.data() + X, TempMost.data() + X, Least.data() + X, Most.data() + X, N);
		}

		float DirX[Lines], DirY[Lines];
		for (int Line = 0; Line < Lines; ++Line)
		{
			const float Angle = 6.2831853f * (Line + 0.5f) / Lines;
			DirX[Line] = std::cos(Angle);
			DirY[Line] = std::sin(Angle);
		}

		std::vector<uint8_t> Values(Grid.Tops.size(), UseCircle);
		for (int Y = First; Y < End; ++Y)
		{
			for (int X = First; X < End; ++X)
			{
				const int Cell = Y * N + X;
				for (int At = Grid.TopStart[Cell]; At < Grid.TopStart[Cell + 1]; ++At)
				{
					const float Test = Grid.Tops[At] + TestHeight;
					if (Least[Cell] <= Test && Most[Cell] > Test)
					{
						Values[At] = SolveSurface(Grid, X, Y, Grid.Tops[At], DirX, DirY, Stretch);
					}
				}
			}
		}
		Round(Grid, First, End, Values);

		//only matters beside surfaces
		std::vector<uint8_t> Marked(Values);
		for (int Y = Margin; Y < Margin + SlotCells; ++Y)
		{
			for (int X = Margin; X < Margin + SlotCells; ++X)
			{
				const int Cell = Y * N + X;
				for (int At = Grid.TopStart[Cell]; At < Grid.TopStart[Cell + 1]; ++At)
				{
					if (Values[At] != WallCell)
					{
						continue;
					}
					bool bBeside = false;
					for (int Side = 0; Side < 9; ++Side)
					{
						const int Next = Grid.Step(Cell + Side % 3 - 1 + (Side / 3 - 1) * N, Grid.Tops[At]);
						bBeside |= Next >= 0 && Values[Next] != UseCircle && Values[Next] != WallCell;
					}
					Marked[At] = bBeside ? WallCell : UseCircle;
				}
			}
		}

		//keep what pixels need
		struct FKept
		{
			float Height;
			uint8_t Value;
			uint8_t Run;
		};
		//all kept surfaces in one list, a span per cell
		struct FCellSpan
		{
			int Start = 0;
			int Count = 0;
		};
		constexpr int TotalSlotCells = SlotCells * SlotCells;
		std::vector<FKept> KeptData;
		KeptData.reserve(TotalSlotCells * 2);
		std::vector<FCellSpan> CellSpans(TotalSlotCells);
		for (int Y = 0; Y < SlotCells; ++Y)
		{
			for (int X = 0; X < SlotCells; ++X)
			{
				const int Cell = (Y + Margin) * N + X + Margin;
				const int Flat = Y * SlotCells + X;
				CellSpans[Flat].Start = static_cast<int>(KeptData.size());
				for (int At = Grid.TopStart[Cell]; At < Grid.TopStart[Cell + 1]; ++At)
				{
					bool bKeep = Marked[At] != UseCircle;
					for (int Other = Grid.TopStart[Cell]; !bKeep && Other < Grid.TopStart[Cell + 1]; ++Other)
					{
						const float Below = Grid.Tops[At] - Grid.Tops[Other];
						bKeep = Marked[Other] != UseCircle && Below <= ReachDown && Below >= -ReachUp;
					}
					if (bKeep)
					{
						KeptData.push_back({ Grid.Tops[At], Marked[At], Marked[At] == WallCell ? Grid.RunAt(Cell, Grid.Tops[At]) : NoRun });
					}
				}
				CellSpans[Flat].Count = static_cast<int>(KeptData.size()) - CellSpans[Flat].Start;
			}
		}

		//too many: drop from the bottom only
		int PileLimit = MaxLayers;
		for (;; --PileLimit)
		{
			size_t Total = 0;
			for (const FCellSpan& Span : CellSpans)
			{
				Total += std::min(Span.Count, PileLimit);
			}
			if (Total <= static_cast<size_t>(MaxPages) * PageTexels)
			{
				break;
			}
		}
		float Base = 1.0e9f;
		for (FCellSpan& Span : CellSpans)
		{
			if (Span.Count > PileLimit)
			{
				Span.Start += Span.Count - PileLimit;
				Span.Count = PileLimit;
			}
			if (Span.Count > 0)
			{
				Base = std::min(Base, KeptData[Span.Start].Height);
			}
		}

		Out.Heads.clear();
		Out.Surfaces.clear();
		Out.Base = 0.0f;
		if (Base > 0.5e9f)
		{
			return;
		}
		Out.Base = std::floor(Base / HeightStep) * HeightStep;
		Out.Heads.reserve(PageTexels);
		for (const FCellSpan& Span : CellSpans)
		{
			const int Start = static_cast<int>(Out.Surfaces.size());
			Out.Heads.push_back({ static_cast<uint8_t>(Span.Count), static_cast<uint8_t>(Start / 256), static_cast<uint8_t>(Start % 256) });
			for (int Index = Span.Start; Index < Span.Start + Span.Count; ++Index)
			{
				const FKept& One = KeptData[Index];
				const int Steps = std::min(HighestStep, static_cast<int>((One.Height - Out.Base) / HeightStep + 0.5f));
				Out.Surfaces.push_back({ One.Value, static_cast<uint8_t>(Steps / 256), static_cast<uint8_t>(Steps % 256), One.Run });
			}
		}
	}
}
