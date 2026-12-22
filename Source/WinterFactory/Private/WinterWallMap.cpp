#include "WinterWallMap.h"
#include "AbstractInstanceManager.h"
#include "Async/Async.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableFoundation.h"
#include "Buildables/FGBuildableStair.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "InstanceData.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/QueuedThreadPool.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "WinterCore.h"

namespace
{
	constexpr double CellCm = WinterWallSolve::CellCm;
	constexpr double TileCm = WinterWallSolve::TileCells * CellCm;
	constexpr int32 SlotCells = WinterWallSolve::SlotCells;

	//look again when moved or changed
	constexpr double MoveStep = 4000.0;
	//margin beyond the reach
	constexpr double ScanMargin = 10000.0;
	//drop margin
	constexpr double KeepMargin = 5000.0;
	//watch every 4th update
	constexpr int32 WatchEvery = 4;
	//time budgets per frame
	constexpr double ScanBudget = 0.0015;
	//what the scan always gets
	constexpr double ScanLeast = 0.0004;
	constexpr double WatchBudget = 0.00025;
	//pieces being built are hidden
	constexpr double HiddenScale = 0.02;
	//background tiles at once
	constexpr int32 MostJobs = 2;
	//stack of a solving thread
	constexpr uint32 SolveStack = 1024 * 1024;

	const FName OnParameter(TEXT("WallMapOn"));

	//every placed instanced piece
	template <typename FUse>
	void ForEachPieceMesh(const UWorld& Owner, const FUse& Use)
	{
		ForEachObjectOfClass(ULightweightHierarchicalInstancedStaticMeshComponent::StaticClass(), [&](UObject* Object)
		{
			ULightweightHierarchicalInstancedStaticMeshComponent* Component = static_cast<ULightweightHierarchicalInstancedStaticMeshComponent*>(Object);
			if (Component->GetWorld() == &Owner && Component->IsRegistered() && Component->GetStaticMesh() && Component->GetInstanceCount() > 0)
			{
				Use(*Component);
			}
		}, true);
	}

	//pieces with holes, the snow goes through; no game data says so, collision boxes are solid
	bool HasHoles(const FString& Name)
	{
		const auto Has = [&Name](const TCHAR* Part) { return Name.Contains(Part); };
		return Has(TEXT("Railing")) || Has(TEXT("Frame")) || (Has(TEXT("Fence")) && !Has(TEXT("Tarp")))
			|| (Has(TEXT("_Gate")) && !Has(TEXT("Automated")));
	}

	//piece within a square around a point
	bool IsNear(const FInstancedStaticMeshInstanceData& Instance, const FTransform& ToWorld, const bool bIdentity, const FVector2D& Around, const double Reach)
	{
		const FVector Place = WinterInstanceLocation(Instance.Transform, ToWorld, bIdentity);
		return FMath::Abs(Place.X - Around.X) <= Reach && FMath::Abs(Place.Y - Around.Y) <= Reach;
	}

	//order independent number per piece
	uint64 PlaceNumber(const FInstancedStaticMeshInstanceData& Instance, const UStaticMesh* Mesh)
	{
		uint64 Number = PointerHash(Mesh);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Number = (Number ^ static_cast<uint64>(FMath::RoundToInt64(Instance.Transform.M[3][Axis]))) * 0x9E3779B97F4A7C15ull;
			Number ^= Number >> 29;
		}
		return Number;
	}

	FIntPoint TileOf(const FVector2D& Place)
	{
		//cells on whole world cells
		return FIntPoint(FMath::FloorToInt((Place.X + 0.5 * CellCm) / TileCm), FMath::FloorToInt((Place.Y + 0.5 * CellCm) / TileCm));
	}

	FVector2D MiddleOf(const FIntPoint& Tile)
	{
		return FVector2D(Tile.X + 0.5, Tile.Y + 0.5) * TileCm;
	}

	//render thread frees the copy
	void Upload(UTexture2D& Texture, const int32 X, const int32 Y, const int32 Width, const int32 Height, const void* Data, const int32 TexelBytes)
	{
		const int32 Bytes = Width * Height * TexelBytes;
		uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Bytes));
		FMemory::Memcpy(Copy, Data, Bytes);
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(X, Y, 0, 0, Width, Height);
		Texture.UpdateTextureRegions(0, 1, Region, Width * TexelBytes, TexelBytes, Copy, [](uint8* Done, const FUpdateTextureRegion2D* Regions)
		{
			FMemory::Free(Done);
			delete Regions;
		});
	}
}

FWinterWallMap::~FWinterWallMap()
{
	Stop();
}

//start
void FWinterWallMap::Start(UWorld& InWorld)
{
	if (bRunning)
	{
		return;
	}
	World = &InWorld;
	Range = 0.0f;
	WatchDelay = 0;
	bWatching = false;
	bPiecesChanged = false;
	bRecheck = false;
	bLoading = false;
	Updates = 0;
	bWarnedFull = false;
	//own threads, not the engine's workers: with few cores a long solve there froze the game
	Solvers = FQueuedThreadPool::Allocate();
	verify(Solvers->Create(MostJobs, SolveStack, TPri_BelowNormal, TEXT("WinterWalls")));
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterWallMap::Tick), 0.0f);
	bRunning = true;
}

//stop, the materials then see no map
void FWinterWallMap::Stop()
{
	if (!bRunning)
	{
		return;
	}
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	for (FJob& Job : Jobs)
	{
		Job.Result.Wait();
	}
	Jobs.Empty();
	Solvers->Destroy();
	delete Solvers;
	Solvers = nullptr;
	const UWorld* Owner = World.Get();
	if (Owner && !Owner->bIsTearingDown)
	{
		WriteOn(false);
	}
	Scan.Reset();
	Coming.Reset();
	ComingComponents.Empty();
	ComingShapes.Empty();
	Watched.Empty();
	Tiles.Empty();
	Queue.Empty();
	FreeSlots.Empty();
	Map.Reset();
	Index.Reset();
	Pieces.Empty();
	World.Reset();
	bRunning = false;
}

UTexture* FWinterWallMap::GetMap() const
{
	return Map.Get();
}

UTexture* FWinterWallMap::GetIndex() const
{
	return Index.Get();
}

//periodic
void FWinterWallMap::Update(const float InRange, const float InStretch)
{
	UWorld* Owner = World.Get();
	if (!Owner || !Owner->HasBegunPlay())
	{
		return;
	}
	const APlayerController* Controller = Owner->GetFirstPlayerController();
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (!Pawn || Pawn->IsA<ADefaultPawn>() || !EnsureTextures())
	{
		return;
	}
	const FVector Where = Pawn->GetActorLocation();
	Middle = FVector2D(Where.X, Where.Y);
	//range or edge length changed
	const bool bReachChanged = Range != InRange || Stretch != InStretch;
	Range = InRange;
	Stretch = InStretch;
	WriteOn(true);

	const bool bSettle = WinterSettleCheck(Updates++);
	bRecheck |= bSettle;
	bLoading &= !bSettle;
	if (!Coming.IsValid())
	{
		if (!Scan.IsValid() || bRecheck || bPiecesChanged || FVector2D::Distance(Middle, ScanAt) > MoveStep || ScanRange != Range)
		{
			bRecheck = false;
			StartScan(Where);
		}
		else if (!bWatching && ++WatchDelay >= WatchEvery)
		{
			StartWatch();
		}
	}
	if (Scan.IsValid() && (bReachChanged || TileOf(Middle) != PlannedTile))
	{
		Plan();
	}
}

//the two textures, the index empty
bool FWinterWallMap::EnsureTextures()
{
	if (Map.IsValid() && Index.IsValid())
	{
		return true;
	}
	const auto Make = [](const int32 Width, const int32 Height, const EPixelFormat Format) -> UTexture2D*
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, Format);
		if (Texture)
		{
			//plain numbers, read texel by texel
			Texture->SRGB = false;
			Texture->Filter = TF_Nearest;
			Texture->AddressX = TA_Clamp;
			Texture->AddressY = TA_Clamp;
			Texture->NeverStream = true;
			Texture->UpdateResource();
		}
		return Texture;
	};
	UTexture2D* NewMap = Make(AtlasSlots * SlotCells, AtlasSlots * SlotCells, PF_B8G8R8A8);
	UTexture2D* NewIndex = Make(IndexTiles * IndexTexels, IndexTiles, PF_A32B32G32R32F);
	if (!NewMap || !NewIndex)
	{
		return false;
	}
	Map.Reset(NewMap);
	Index.Reset(NewIndex);

	TArray<FLinearColor> Empty;
	Empty.Init(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f), IndexTiles * IndexTexels * IndexTiles);
	Upload(*NewIndex, 0, 0, IndexTiles * IndexTexels, IndexTiles, Empty.GetData(), sizeof(FLinearColor));

	Tiles.Empty();
	FreeSlots.Reset();
	for (int32 Slot = AtlasSlots * AtlasSlots - 1; Slot >= 0; --Slot)
	{
		FreeSlots.Add(Slot);
	}
	return true;
}

//meshes that matter, from the buildable classes
void FWinterWallMap::ReadPieceKinds()
{
	//by name, headers can be old
	const FBoolProperty* Stops = FindFProperty<FBoolProperty>(AFGBuildable::StaticClass(), TEXT("mAffectsOcclusion"));
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class->IsChildOf(AFGBuildable::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists | CLASS_Deprecated))
		{
			continue;
		}
		const AFGBuildable* Defaults = Cast<AFGBuildable>(Class->GetDefaultObject(false));
		const UAbstractInstanceDataObject* Data = Defaults ? Defaults->GetLightweightInstanceData() : nullptr;
		if (!Data)
		{
			continue;
		}
		//everything closed but foundations is in the way, the game leaves many walls unflagged
		const bool bFoundation = Class->IsChildOf(AFGBuildableFoundation::StaticClass());
		const bool bStops = !HasHoles(Class->GetName()) && (!bFoundation || (Stops && Stops->GetPropertyValue_InContainer(Defaults)));
		const bool bWalked = bFoundation || Class->IsChildOf(AFGBuildableStair::StaticClass());
		for (const FInstanceData& Instance : Data->GetInstanceData())
		{
			if (Instance.StaticMesh)
			{
				FPiece& Piece = Pieces.FindOrAdd(Instance.StaticMesh.Get());
				if ((bStops && !Piece.bStops) || (bWalked && !Piece.bWalked))
				{
					//its shape carries this: read again
					Piece.bStops |= bStops;
					Piece.bWalked |= bWalked;
					Piece.Shape.Reset();
				}
			}
		}
	}
}

//collision parts, else the bounds box
TSharedPtr<const FWinterWallMap::FShape> FWinterWallMap::ReadShape(UStaticMesh& Mesh, const bool bStops)
{
	TSharedPtr<FShape> Shape = MakeShared<FShape>();
	Shape->bStops = bStops;
	if (const UBodySetup* Body = Mesh.GetBodySetup())
	{
		for (const FKBoxElem& Box : Body->AggGeom.BoxElems)
		{
			Shape->Elements.Add({ Box.Center, Box.Rotation.Quaternion(), 0.5 * FVector(Box.X, Box.Y, Box.Z), {} });
		}
		for (const FKConvexElem& Hull : Body->AggGeom.ConvexElems)
		{
			const FTransform Placed = Hull.GetTransform();
			//box only if the hull is empty
			FElement& Element = Shape->Elements.Add_GetRef({ Placed.TransformPosition(Hull.ElemBox.GetCenter()), Placed.GetRotation(), Hull.ElemBox.GetExtent() * Placed.GetScale3D(), {} });
			for (const int32 Number : Hull.IndexData)
			{
				Element.Points.Add(Placed.TransformPosition(Hull.VertexData[Number]));
			}
		}
	}
	if (Shape->Elements.IsEmpty())
	{
		const FBox Bounds = Mesh.GetBoundingBox();
		Shape->Elements.Add({ Bounds.GetCenter(), FQuat::Identity, Bounds.GetExtent(), {} });
	}
	return Shape;
}

//known meshes and new ones, true if any is new
bool FWinterWallMap::ListPieceMeshes(FMeshList& Out) const
{
	Out.Reset();
	bool bUnknown = false;
	ForEachPieceMesh(*World, [this, &Out, &bUnknown](ULightweightHierarchicalInstancedStaticMeshComponent& Component)
	{
		const FPiece* Piece = Pieces.Find(Component.GetStaticMesh());
		bUnknown |= !Piece;
		if (!Piece || Piece->bStops || Piece->bWalked)
		{
			Out.Add(&Component);
		}
	});
	return bUnknown;
}

//watch places, pieces get moved after building
void FWinterWallMap::StartWatch()
{
	ListPieceMeshes(Watched);
	WatchComponent = 0;
	WatchInstance = 0;
	WatchSum = 0;
	WatchDelay = 0;
	bWatching = true;
}

//sum places over frames, compare
void FWinterWallMap::ContinueWatch()
{
	const double Begun = FPlatformTime::Seconds();
	const double Reach = ScanRange + ScanMargin;
	while (WatchComponent < Watched.Num())
	{
		const ULightweightHierarchicalInstancedStaticMeshComponent* Component = Watched[WatchComponent].Get();
		const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
		const int32 Count = Mesh ? Component->PerInstanceSMData.Num() : 0;
		const FTransform ToWorld = Component ? Component->GetComponentTransform() : FTransform::Identity;
		const bool bIdentity = ToWorld.Equals(FTransform::Identity, 1.e-4f);
		for (const int32 End = FMath::Min(Count, WatchInstance + 512); WatchInstance < End; ++WatchInstance)
		{
			const FInstancedStaticMeshInstanceData& Data = Component->PerInstanceSMData[WatchInstance];
			if (IsNear(Data, ToWorld, bIdentity, ScanAt, Reach))
			{
				WatchSum += PlaceNumber(Data, Mesh);
			}
		}
		if (WatchInstance >= Count)
		{
			++WatchComponent;
			WatchInstance = 0;
		}
		if (FPlatformTime::Seconds() - Begun > WatchBudget)
		{
			return;
		}
	}
	bPiecesChanged = WatchSum != ScanSum;
	bWatching = false;
}

//list what there is to look through
void FWinterWallMap::StartScan(const FVector& Where)
{
	//new mesh, read classes again
	if (ListPieceMeshes(ComingComponents))
	{
		ReadPieceKinds();
		//still unknown: not a building piece
		for (const TWeakObjectPtr<ULightweightHierarchicalInstancedStaticMeshComponent>& Weak : ComingComponents)
		{
			if (const ULightweightHierarchicalInstancedStaticMeshComponent* Component = Weak.Get())
			{
				Pieces.FindOrAdd(Component->GetStaticMesh());
			}
		}
		//the classes can change what counts
		ListPieceMeshes(ComingComponents);
	}

	Coming = MakeShared<FScan>();
	ComingShapes.Reset();
	ComingComponent = 0;
	ComingInstance = 0;
	ComingSum = 0;
	ScanAt = FVector2D(Where.X, Where.Y);
	ScanRange = Range;
	bWatching = false;
	bPiecesChanged = false;
	WatchDelay = 0;
}

//bin the pieces, a bit each frame
void FWinterWallMap::ContinueScan()
{
	const double Begun = FPlatformTime::Seconds();
	const double Reach = ScanRange + ScanMargin;
	const double Budget = bLoading ? TNumericLimits<double>::Max() : FMath::Max(ScanLeast, ScanBudget - WinterTimeSpent());
	int32 Since = 0;
	bool bTimeUp = false;
	while (ComingComponent < ComingComponents.Num() && !bTimeUp)
	{
		const ULightweightHierarchicalInstancedStaticMeshComponent* Component = ComingComponents[ComingComponent].Get();
		UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
		FPiece* Piece = Mesh ? Pieces.Find(Mesh) : nullptr;
		const int32 Count = Piece ? Component->GetInstanceCount() : 0;
		if (Piece && !Piece->Shape.IsValid())
		{
			Piece->Shape = ReadShape(*Mesh, Piece->bStops);
		}
		int32 Shape = INDEX_NONE;
		if (Piece)
		{
			if (const int32* Known = ComingShapes.Find(Piece->Shape.Get()))
			{
				Shape = *Known;
			}
			else
			{
				Shape = Coming->Shapes.Add(Piece->Shape);
				ComingShapes.Add(Piece->Shape.Get(), Shape);
			}
		}

		const FTransform ToWorld = Component ? Component->GetComponentTransform() : FTransform::Identity;
		const bool bIdentity = ToWorld.Equals(FTransform::Identity, 1.e-4f);
		for (; ComingInstance < Count; ++ComingInstance)
		{
			if (++Since >= 128)
			{
				Since = 0;
				if (FPlatformTime::Seconds() - Begun > Budget)
				{
					bTimeUp = true;
					break;
				}
			}
			//far ones before the costly transform
			if (!Component->PerInstanceSMData.IsValidIndex(ComingInstance) || !IsNear(Component->PerInstanceSMData[ComingInstance], ToWorld, bIdentity, ScanAt, Reach))
			{
				continue;
			}
			FTransform Transform;
			if (!Component->GetInstanceTransform(ComingInstance, Transform, true))
			{
				continue;
			}
			//for the watching
			ComingSum += PlaceNumber(Component->PerInstanceSMData[ComingInstance], Mesh);
			if (Transform.GetScale3D().GetAbsMax() < HiddenScale)
			{
				continue;
			}
			const FVector Location = Transform.GetLocation();
			FBin& Bin = Coming->Bins.FindOrAdd(TileOf(FVector2D(Location.X, Location.Y)));
			Bin.Instances.Add({ FTransform3f(Transform), Shape });
			Bin.bStops |= Piece->Shape->bStops;
			//order independent
			const FIntVector Rounded(FMath::RoundToInt(Location.X), FMath::RoundToInt(Location.Y), FMath::RoundToInt(Location.Z));
			const int32 Turn = FMath::RoundToInt(Transform.Rotator().Yaw);
			Bin.Signature += HashCombineFast(HashCombineFast(GetTypeHash(Rounded), PointerHash(Mesh)), GetTypeHash(Turn));
		}
		if (!bTimeUp)
		{
			++ComingComponent;
			ComingInstance = 0;
		}
	}

	if (ComingComponent < ComingComponents.Num())
	{
		return;
	}
	Scan = Coming;
	ScanSum = ComingSum;
	//the pieces are in
	bLoading &= Scan->Bins.IsEmpty();
	Coming.Reset();
	ComingComponents.Reset();
	ComingShapes.Reset();
	Plan();
}

//tile and its eight neighbours
uint32 FWinterWallMap::SignatureAt(const FIntPoint& Tile, bool& bOutStops) const
{
	uint32 Signature = 0;
	bOutStops = false;
	for (int32 Y = -1; Y <= 1; ++Y)
	{
		for (int32 X = -1; X <= 1; ++X)
		{
			if (const FBin* Bin = Scan->Bins.Find(Tile + FIntPoint(X, Y)))
			{
				Signature = HashCombineFast(Signature, HashCombineFast(Bin->Signature, GetTypeHash(FIntPoint(X, Y))));
				bOutStops |= Bin->bStops;
			}
		}
	}
	return Signature;
}

//drop and queue tiles
void FWinterWallMap::Plan()
{
	PlannedTile = TileOf(Middle);
	Queue.Reset();

	TArray<FIntPoint> Gone;
	for (const TPair<FIntPoint, FTile>& Tile : Tiles)
	{
		if (FVector2D::Distance(MiddleOf(Tile.Key), Middle) > Range + KeepMargin)
		{
			Gone.Add(Tile.Key);
		}
	}
	for (const FIntPoint& Tile : Gone)
	{
		Drop(Tile);
	}

	//reach to the tile's corner
	const double Reach = Range + 0.71 * TileCm;
	const int32 Around = FMath::CeilToInt(Reach / TileCm);
	for (int32 Y = -Around; Y <= Around; ++Y)
	{
		for (int32 X = -Around; X <= Around; ++X)
		{
			const FIntPoint Tile = PlannedTile + FIntPoint(X, Y);
			if (FVector2D::Distance(MiddleOf(Tile), Middle) > Reach)
			{
				continue;
			}
			//nothing to work out
			bool bStops = false;
			const uint32 Signature = SignatureAt(Tile, bStops);
			if (!bStops)
			{
				Drop(Tile);
				continue;
			}
			const FTile* Known = Tiles.Find(Tile);
			if (!Known || Known->Signature != Signature || Known->Stretch != Stretch || (Known->Missing > 0 && Known->Missing <= FreeSlots.Num()))
			{
				Queue.Add(Tile);
			}
		}
	}
	const FVector2D From = Middle;
	Queue.Sort([From](const FIntPoint& A, const FIntPoint& B) { return FVector2D::DistSquared(MiddleOf(A), From) > FVector2D::DistSquared(MiddleOf(B), From); });
}

//nearest tiles to workers
void FWinterWallMap::LaunchJobs()
{
	while (Jobs.Num() < MostJobs && !Queue.IsEmpty())
	{
		const FIntPoint Tile = Queue.Pop(EAllowShrinking::No);
		if (Jobs.ContainsByPredicate([&Tile](const FJob& Job) { return Job.Tile == Tile; }))
		{
			continue;
		}
		bool bStops = false;
		const uint32 Signature = SignatureAt(Tile, bStops);

		//worker only reads
		Jobs.Add({ Tile, Signature, Stretch, AsyncPool(*Solvers, [Look = Scan, Tile, Reach = Stretch]()
		{
			//grid corner
			const int32 Margin = WinterWallSolve::MarginFor(Reach);
			const int32 GridCells = SlotCells + 2 * Margin;
			const double Back = (1 + Margin) * CellCm + 0.5 * CellCm;
			const FVector Corner(Tile.X * TileCm - Back, Tile.Y * TileCm - Back, 0.0);
			const double Size = GridCells * CellCm;

			WinterWallSolve::FGrid Grid(GridCells);
			std::vector<float> Triangles;
			TArray<FVector, TInlineAllocator<64>> Points;
			for (int32 Y = -1; Y <= 1; ++Y)
			{
				for (int32 X = -1; X <= 1; ++X)
				{
					const FBin* Bin = Look->Bins.Find(Tile + FIntPoint(X, Y));
					if (!Bin)
					{
						continue;
					}
					for (const FInstance& Instance : Bin->Instances)
					{
						const FShape& Shape = *Look->Shapes[Instance.Shape];
						const FTransform Transform(Instance.Transform);
						for (const FElement& Element : Shape.Elements)
						{
							const FVector Center = Transform.TransformPosition(Element.Center) - Corner;
							const FVector Sides[3] = {
								Transform.TransformVector(Element.Rotation.GetAxisX() * Element.Half.X),
								Transform.TransformVector(Element.Rotation.GetAxisY() * Element.Half.Y),
								Transform.TransformVector(Element.Rotation.GetAxisZ() * Element.Half.Z) };
							const double Around = Sides[0].Size() + Sides[1].Size() + Sides[2].Size();
							//only what reaches into the grid
							if (Around < 1.0|| Center.X + Around < 0.0 || Center.Y + Around < 0.0 || Center.X - Around > Size || Center.Y - Around > Size)
							{
								continue;
							}

							//upright box: outline and heights
							int32 Up = INDEX_NONE;
							for (int32 Side = 0; Side < 3 && Element.Points.IsEmpty(); ++Side)
							{
								if (FMath::Abs(Sides[Side].GetSafeNormal().Z) > 0.999)
								{
									Up = Side;
								}
							}
							if (Up != INDEX_NONE)
							{
								const FVector2D First(Sides[(Up + 1) % 3].X, Sides[(Up + 1) % 3].Y);
								const FVector2D Second(Sides[(Up + 2) % 3].X, Sides[(Up + 2) % 3].Y);
								const double HalfAlong = First.Size();
								const double HalfAcross = Second.Size();
								if (HalfAlong < 1.0 || HalfAcross < 1.0)
								{
									continue;
								}
								const double Height = FMath::Abs(Sides[0].Z) + FMath::Abs(Sides[1].Z) + FMath::Abs(Sides[2].Z);
								const FVector2D Along = First / HalfAlong;
								Grid.Add({ static_cast<float>(Center.X), static_cast<float>(Center.Y), static_cast<float>(Along.X), static_cast<float>(Along.Y),
									static_cast<float>(HalfAlong), static_cast<float>(HalfAcross), static_cast<float>(Center.Z - Height), static_cast<float>(Center.Z + Height), Shape.bStops });
								continue;
							}

							//slanted: triangles
							Points.Reset();
							if (Element.Points.IsEmpty())
							{
								//six sides
								static constexpr int32 Faces[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 } };
								for (const int32 (&Face)[4] : Faces)
								{
									for (const int32 Number : { Face[0], Face[1], Face[2], Face[0], Face[2], Face[3] })
									{
										Points.Add(Center + Sides[0] * (Number & 1 ? 1.0 : -1.0) + Sides[1] * (Number & 2 ? 1.0 : -1.0) + Sides[2] * (Number & 4 ? 1.0 : -1.0));
									}
								}
							}
							else
							{
								for (const FVector& Point : Element.Points)
								{
									Points.Add(Transform.TransformPosition(Point) - Corner);
								}
							}
							Triangles.clear();
							for (const FVector& Point : Points)
							{
								Triangles.insert(Triangles.end(), { static_cast<float>(Point.X), static_cast<float>(Point.Y), static_cast<float>(Point.Z) });
							}
							Grid.Add(Triangles, Shape.bStops);
						}
					}
				}
			}

			TSharedPtr<FResult> Result = MakeShared<FResult>();
			WinterWallSolve::SolveTile(Grid, Result->Surfaces, Reach);
			return Result;
		}) });
	}
}

//pictures first, then the index
void FWinterWallMap::Apply(const FIntPoint& Tile, const uint32 Signature, const float SolvedStretch, const WinterWallSolve::FTileSurfaces& Surfaces)
{
	const int32 Needed = Surfaces.Heads.empty() ? 0 : 1 + Surfaces.Pages();

	//full: drop further tiles
	const double Far = FVector2D::DistSquared(MiddleOf(Tile), Middle);
	while (Needed > FreeSlots.Num())
	{
		FIntPoint Farthest = Tile;
		double Most = Far;
		for (const TPair<FIntPoint, FTile>& Other : Tiles)
		{
			const double Distance = FVector2D::DistSquared(MiddleOf(Other.Key), Middle);
			if (Distance > Most && !Other.Value.Slots.IsEmpty())
			{
				Most = Distance;
				Farthest = Other.Key;
			}
		}
		if (Most <= Far)
		{
			break;
		}
		FTile& Gives = Tiles[Farthest];
		Gives.Missing = Gives.Slots.Num();
		Release(Farthest, Gives);
	}

	FTile Entry;
	Entry.Signature = Signature;
	Entry.Stretch = SolvedStretch;
	if (Needed > FreeSlots.Num())
	{
		//retry when there is room
		Entry.Missing = Needed;
		if (!bWarnedFull)
		{
			bWarnedFull = true;
			UE_LOG(LogWinterFactory, Warning, TEXT("Walls map: all %d pictures are in use, tiles further out stay without"), AtlasSlots * AtlasSlots);
		}
	}
	else if (Needed > 0)
	{
		TArray<FColor> Pixels;
		for (int32 Picture = 0; Picture < Needed; ++Picture)
		{
			//red = share, green blue = height, alpha = wall line
			const std::vector<WinterWallSolve::FTexel>& From = Picture == 0 ? Surfaces.Heads : Surfaces.Surfaces;
			const int32 First = Picture == 0 ? 0 : (Picture - 1) * WinterWallSolve::PageTexels;
			Pixels.Init(FColor(0, 0, 0, 0), WinterWallSolve::PageTexels);
			for (int32 Texel = 0; Texel < WinterWallSolve::PageTexels && First + Texel < static_cast<int32>(From.size()); ++Texel)
			{
				const WinterWallSolve::FTexel& One = From[First + Texel];
				Pixels[Texel] = FColor(One.Value, One.High, One.Low, One.Run);
			}
			const int32 Slot = FreeSlots.Pop(EAllowShrinking::No);
			Entry.Slots.Add(Slot);
			Upload(*Map, Slot % AtlasSlots * SlotCells, Slot / AtlasSlots * SlotCells, SlotCells, SlotCells, Pixels.GetData(), sizeof(FColor));
		}
	}

	//the pictures it had before are free now
	if (FTile* Before = Tiles.Find(Tile))
	{
		Release(Tile, *Before);
	}
	WriteIndex(Tile, Entry, Surfaces.Base);
	Tiles.Add(Tile, MoveTemp(Entry));
}

//a tile's pictures are free again
void FWinterWallMap::Release(const FIntPoint& Tile, FTile& Entry)
{
	if (!Entry.Slots.IsEmpty())
	{
		WriteIndex(Tile, FTile(), 0.0f);
		FreeSlots.Append(Entry.Slots);
		Entry.Slots.Reset();
	}
}

void FWinterWallMap::Drop(const FIntPoint& Tile)
{
	FTile Entry;
	if (Tiles.RemoveAndCopyValue(Tile, Entry))
	{
		Release(Tile, Entry);
	}
}

//index: heads slot, base height, surface pages
void FWinterWallMap::WriteIndex(const FIntPoint& Tile, const FTile& Entry, const float Base)
{
	float Slots[1 + WinterWallSolve::MaxPages] = {};
	for (int32 Picture = 0; Picture < Entry.Slots.Num(); ++Picture)
	{
		Slots[Picture] = Entry.Slots[Picture] + 1.0f;
	}
	const FLinearColor Texels[IndexTexels] = {
		FLinearColor(Slots[0], Base, 0.0f, 0.0f),
		FLinearColor(Slots[1], Slots[2], Slots[3], Slots[4]),
		FLinearColor(Slots[5], Slots[6], Slots[7], Slots[8]) };
	const int32 X = (Tile.X % IndexTiles + IndexTiles) % IndexTiles;
	const int32 Y = (Tile.Y % IndexTiles + IndexTiles) % IndexTiles;
	Upload(*Index, X * IndexTexels, Y, IndexTexels, 1, Texels, sizeof(FLinearColor));
}

//every frame
bool FWinterWallMap::Tick(float /*DeltaTime*/)
{
	const UWorld* Owner = World.Get();
	if (!Owner || Owner->bIsTearingDown || !Map.IsValid() || !Index.IsValid())
	{
		return true;
	}
	if (Coming.IsValid())
	{
		ContinueScan();
	}
	else if (bWatching)
	{
		ContinueWatch();
	}
	if (!Scan.IsValid())
	{
		return true;
	}

	for (int32 Job = Jobs.Num() - 1; Job >= 0; --Job)
	{
		if (Jobs[Job].Result.IsReady())
		{
			const TSharedPtr<FResult> Result = Jobs[Job].Result.Get();
			//not if left behind
			const FIntPoint Tile = Jobs[Job].Tile;
			if (FVector2D::Distance(MiddleOf(Tile), Middle) <= Range + KeepMargin)
			{
				Apply(Tile, Jobs[Job].Signature, Jobs[Job].Stretch, Result->Surfaces);
				//changed meanwhile: redo or drop
				bool bStops = false;
				if (SignatureAt(Tile, bStops) != Jobs[Job].Signature || Jobs[Job].Stretch != Stretch)
				{
					if (bStops)
					{
						Queue.AddUnique(Tile);
					}
					else
					{
						Drop(Tile);
					}
				}
			}
			Jobs.RemoveAtSwap(Job);
			//one upload a frame
			break;
		}
	}
	LaunchJobs();

	return true;
}

//whether the materials read the map
void FWinterWallMap::WriteOn(const bool bOn)
{
	UWorld* Owner = World.Get();
	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, WinterGame::ModCollection, nullptr, LOAD_NoWarn | LOAD_Quiet);
		Collection = Asset;
	}
	UMaterialParameterCollectionInstance* Instance = Owner && Asset ? Owner->GetParameterCollectionInstance(Asset) : nullptr;
	if (Instance && !Instance->SetScalarParameterValue(OnParameter, bOn ? 1.0f : 0.0f) && !bWarnedParameters)
	{
		bWarnedParameters = true;
		UE_LOG(LogWinterFactory, Warning, TEXT("Walls map: MPC_Winter has no WallMapOn, the snow cannot find the map"));
	}
}
