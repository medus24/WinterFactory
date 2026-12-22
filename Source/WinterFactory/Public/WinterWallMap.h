#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "WinterWallSolve.h"

class FQueuedThreadPool;
class ULightweightHierarchicalInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UStaticMesh;
class UTexture;
class UTexture2D;
class UWorld;

//from here no walls map
constexpr float WinterRainOnlyAngle = 0.895f;

//edge stretch for "Cover edge"
inline float WinterEdgeStretch(const float CoverEdge)
{
	return FMath::Min(FMath::Sqrt(FMath::Max(CoverEdge, 0.0f) / 120.0f), WinterWallSolve::MostStretch);
}

//walls map: cover under roofs from the placed pieces
class WINTERFACTORY_API FWinterWallMap
{
public:
	FWinterWallMap() = default;
	~FWinterWallMap();
	//holds running jobs: not copied
	FWinterWallMap(const FWinterWallMap&) = delete;
	FWinterWallMap& operator=(const FWinterWallMap&) = delete;

	bool IsRunning() const { return bRunning; }
	void Start(UWorld& InWorld);
	void Stop();

	//the world just loaded: the first scan is done at once
	void AfterLoad() { bLoading = true; }

	//4x per second
	void Update(float InRange, float InStretch);

	//null while not there
	UTexture* GetMap() const;
	UTexture* GetIndex() const;

private:
	//same numbers in the cover shader
	static constexpr int32 AtlasSlots = 40;
	//index repeats every
	static constexpr int32 IndexTiles = 128;
	static constexpr int32 IndexTexels = 3;

	//box or triangles
	struct FElement
	{
		FVector Center;
		FQuat Rotation;
		FVector Half;
		TArray<FVector> Points;
	};

	//read only for workers
	struct FShape
	{
		bool bStops = false;                  //else only walked on
		TArray<FElement> Elements;
	};

	struct FPiece
	{
		bool bStops = false;
		bool bWalked = false;
		TSharedPtr<const FShape> Shape;
	};

	struct FInstance
	{
		FTransform3f Transform;
		int32 Shape;
	};

	//the pieces with their middle in one tile
	struct FBin
	{
		TArray<FInstance> Instances;
		uint32 Signature = 0;
		bool bStops = false;
	};

	//one scan around a place
	struct FScan
	{
		TArray<TSharedPtr<const FShape>> Shapes;
		TMap<FIntPoint, FBin> Bins;
	};

	//a tile that has been worked out
	struct FTile
	{
		uint32 Signature = 0;
		float Stretch = 1.0f;                 //stretch used
		TArray<int32> Slots;                  //heads, then surfaces
		int32 Missing = 0;                    //pictures it needs and found no room for
	};

	struct FResult
	{
		WinterWallSolve::FTileSurfaces Surfaces;
	};

	struct FJob
	{
		FIntPoint Tile;
		uint32 Signature;
		float Stretch;
		TFuture<TSharedPtr<FResult>> Result;
	};

	using FMeshList = TArray<TWeakObjectPtr<ULightweightHierarchicalInstancedStaticMeshComponent>>;

	bool EnsureTextures();
	void ReadPieceKinds();
	static TSharedPtr<const FShape> ReadShape(UStaticMesh& Mesh, bool bStops);
	bool ListPieceMeshes(FMeshList& Out) const;

	//scan over frames
	void StartScan(const FVector& Where);
	void ContinueScan();

	//watching between scans
	void StartWatch();
	void ContinueWatch();

	//queue wanted tiles
	void Plan();
	uint32 SignatureAt(const FIntPoint& Tile, bool& bOutStops) const;
	void LaunchJobs();
	void Apply(const FIntPoint& Tile, uint32 Signature, float SolvedStretch, const WinterWallSolve::FTileSurfaces& Surfaces);
	void Release(const FIntPoint& Tile, FTile& Entry);
	void Drop(const FIntPoint& Tile);
	void WriteIndex(const FIntPoint& Tile, const FTile& Entry, float Base);
	void WriteOn(bool bOn);

	//every frame
	bool Tick(float DeltaTime);

	bool bRunning = false;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TStrongObjectPtr<UTexture2D> Map;
	TStrongObjectPtr<UTexture2D> Index;
	FTSTicker::FDelegateHandle TickerHandle;
	TMap<TObjectKey<UStaticMesh>, FPiece> Pieces;

	float Range = 0.0f;
	float Stretch = 1.0f;
	FVector2D Middle = FVector2D::ZeroVector;

	//scan in use and next
	TSharedPtr<const FScan> Scan;
	TSharedPtr<FScan> Coming;
	FMeshList ComingComponents;
	TMap<const FShape*, int32> ComingShapes;
	int32 ComingComponent = 0;
	int32 ComingInstance = 0;
	FVector2D ScanAt = FVector2D::ZeroVector;
	float ScanRange = 0.0f;

	//watch sums
	uint64 ScanSum = 0;
	uint64 ComingSum = 0;
	uint64 WatchSum = 0;
	FMeshList Watched;
	int32 WatchComponent = 0;
	int32 WatchInstance = 0;
	int32 WatchDelay = 0;
	bool bWatching = false;
	bool bPiecesChanged = false;
	bool bRecheck = false;              //after loading
	bool bLoading = false;              //scan not rationed yet
	int32 Updates = 0;

	TMap<FIntPoint, FTile> Tiles;
	TArray<int32> FreeSlots;
	TArray<FIntPoint> Queue;            //nearest last
	TArray<FJob> Jobs;
	FQueuedThreadPool* Solvers = nullptr;   //own threads, while running
	FIntPoint PlannedTile = FIntPoint::ZeroValue;

	bool bWarnedFull = false;
	bool bWarnedParameters = false;
};
