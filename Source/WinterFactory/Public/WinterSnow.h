#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/ObjectKey.h"
#include "WinterSettings.h"
#include "WinterMoverSnow.h"
#include "WinterSurfaceCopy.h"

class ADecalActor;
class UDecalComponent;
class USkeletalMeshComponent;
class UPrimitiveComponent;
class ULightComponent;
class USceneComponent;
class UFoliageInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UMaterialParameterCollectionInstance;
class UMeshComponent;
class UTexture;
class UWorld;
class ULevel;
class AFGBuildableFactory;
class APawn;
class UTexture2D;
class AActor;
class FWinterStencilMarker;
class FWinterActorCache;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;


//flat snow kinds
enum class EFlatKind : uint8 { Terrain, Cliffs, Rocks, Trees, Bushes, Grass, Plants, ResourceNodes, Other };

class WINTERFACTORY_API FWinterSnowDecal
{
public:
	~FWinterSnowDecal();

	bool IsRunning() const { return bRunning; }

	void Start(UWorld& World, const FWinterSettings& Settings);
	void Stop();
	void Shutdown();
	//weather away: nothing runs, the plain snow tags stay
	void Pause();
	//once a second while away
	void KeepPaused(UWorld& World);

	//shared actor cache
	void SetActorCache(FWinterActorCache* InCache) { ActorCache = InCache; MoverSnow.SetActorCache(InCache); }

	void Apply(const FWinterSettings& Settings);

	//0 = boxes hidden
	void SetPresence(float Value);
	//null while glass gets no snow
	UMaterialInterface* GetGlassMaterial() const { return GlassInstance.Get(); }

	void SetCoverTextures(const class FWinterRainMap& Cover);
	void SetWallTextures(UTexture* Walls, UTexture* Index);
	void SetGroundTextures(UTexture* ImprintA, UTexture* ImprintB, UTexture* ImprintFar, UTexture* HeatTexture, UTexture* PatternTexture, UTexture* PatternNearTexture);

private:
	//apply flags every tick
	bool Tick(float DeltaTime);

	void ShowBox();
	float Presence = 1.0f;

	UMaterialInstanceDynamic* MakeMaterial(UWorld& World, const FWinterSettings& Settings, FString& OutName) const;
	//snow on glass, made while its setting is on
	void MakeGlassMaterial(const FWinterSettings& Settings);

	//material values
	UMaterialParameterCollectionInstance* GetParameters();
	void WriteScalar(FName Name, float Value);
	void WriteParameters(const FWinterSettings& Settings);
	void ApplyTextures(bool bWantRealSnow);

	//foliage, found by the walk below and when a level streams in
	int32 PatchFoliageTypes();
	void QueueFoliage(const AActor& Owner);
	//what is loaded already, once per start
	void QueueLoadedFoliage(UWorld& World);
	//nearest last, it is taken first
	void SortFoliage(const FVector& From);
	bool bSortFoliage = false;
	void OnLevelAdded(ULevel* Level, UWorld* World);
	FDelegateHandle LevelHandle;

	//players
	void ScanPlayers(UWorld& World);
	void RestorePlayers();
	void MakePlayerMaterial(const FWinterSettings& Settings);
	static constexpr int32 PlayerSpots = 4;
	void PlaceSpot(AActor& Character, int32 Spot, USceneComponent& Parent, FName Socket, const FVector& Offset, float Radius, float HalfDepth);

	//creatures
	void ScanCreatures(UWorld& World);
	void RestoreCreatures();

	//new actors, a little each frame
	void StartNaturalScan(UWorld& World, const FVector& CameraLocation);
	void StepNaturalScan();
	void LookAtNatural(AActor& Owner);
	//by mesh
	EFlatKind KindOfMesh(const UStaticMesh* Mesh);
	void FinishNaturalScan();
	static uint32 FlatMaskOf(const FWinterSettings& Settings);
	bool KeepsFlat(EFlatKind Kind) const { return (FlatMask & (1u << uint32(Kind))) != 0; }
	uint32 FlatMask = 0;
	void RestoreNatural();
	//everything but the plain snow tags
	void Halt();

	bool bRunning = false;
	bool bPaused = false;

	//snow textures
	bool bTexturesSet = false;
	bool bRealSnowSet = false;
	bool bWarnedRealSnow = false;
	bool bWantRealSnow = false;

	//settings
	bool bSnowPlayers = true;
	bool bSnowCreatures = true;

	double NextPlayerScan = 0.0;
	FString ActiveName;
	bool bPlaced = false;

	//decal
	TWeakObjectPtr<UWorld> WorldPtr;
	TWeakObjectPtr<ADecalActor> Actor;
	TStrongObjectPtr<UMaterialInstanceDynamic> Instance;
	TStrongObjectPtr<UMaterialInstanceDynamic> GlassInstance;

	//textures from other features
	TWeakObjectPtr<UTexture> RoofTexture;
	TWeakObjectPtr<UTexture> WallTexture;
	TWeakObjectPtr<UTexture> WallIndexTexture;
	TWeakObjectPtr<UTexture> TerrainTextures[4];
	TWeakObjectPtr<UTexture> ImprintTextures[2];
	TWeakObjectPtr<UTexture> ImprintFarTexture;
	TWeakObjectPtr<UTexture> HeatTexture;
	TWeakObjectPtr<UTexture> PatternTexture;
	TWeakObjectPtr<UTexture> PatternNearTexture;

	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TMap<FName, float> Written;
	TArray<TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>> PendingFoliage;
	//what is in it, each only once
	TSet<TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>> QueuedFoliage;
	TMap<TWeakObjectPtr<UMeshComponent>, bool> ChangedPlayers;

	//snow on players
	struct FPlayerSnow
	{
		TWeakObjectPtr<UDecalComponent> Decals[PlayerSpots];
	};
	TMap<TWeakObjectPtr<AActor>, FPlayerSnow> PlayerSnow;

	//stencil mark on a mesh
	struct FMeshMark
	{
		bool bDrawn = false;  //game
		int32 Stencil = 0;    //game
		int32 Given = 0;      //mod
	};
	TMap<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark> PlayerMarks;

	//add mark, false if game uses the stencil
	static bool MarkMesh(TMap<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark>& Marks, UPrimitiveComponent& Mesh, int32 Wanted);
	//return to default
	static void RestoreMarks(TMap<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark>& Marks);

	//creature marks (flat snow only)
	TMap<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark> CreatureMarks;

	//tagged with contact shadows off
	TMap<TWeakObjectPtr<UPrimitiveComponent>, bool> NaturalTags;
	static void TagNatural(TMap<TWeakObjectPtr<UPrimitiveComponent>, bool>& Tags, UPrimitiveComponent& Component);
	TArray<TWeakObjectPtr<UPrimitiveComponent>> PendingNatural;
	double NextNaturalScan = 0.0;
	//current scan
	struct FNaturalFound
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		double DistanceSquared;
	};
	struct FNaturalLevel
	{
		TWeakObjectPtr<const ULevel> Level;
		int32 Next;
	};
	TArray<FNaturalLevel> NaturalLevels;
	//actors done per level
	TMap<TWeakObjectPtr<const ULevel>, int32> NaturalDone;
	int32 NaturalLooks = 0;
	TArray<FNaturalFound> NaturalFound;
	FVector NaturalFrom = FVector::ZeroVector;
	//classes found once per scan
	TWeakObjectPtr<const UClass> HLODClass;
	TWeakObjectPtr<const UClass> LandscapeActorClass;
	TWeakObjectPtr<const UClass> LandscapeComponentClass;
	TWeakObjectPtr<const UClass> EdibleClass;
	TMap<TWeakObjectPtr<const UStaticMesh>, EFlatKind> MeshKinds;
	TMap<TWeakObjectPtr<const UClass>, bool> PlainClasses;
	int32 NaturalIdleScans = 0;

	TStrongObjectPtr<UMaterialInstanceDynamic> PlayerInstance;
	FString PlayerName;

	static void RemovePlayerSnow(FPlayerSnow& Snow);

	//snow on movers
	FWinterMoverSnow MoverSnow;

	//creatures that receive decals
	TArray<TWeakObjectPtr<UMeshComponent>> ChangedCreatures;

	static ADecalActor* SpawnBox(UWorld& World, UMaterialInterface& Material);
	bool bFlatSnow = false;

	//own surface copy
	FWinterSurfaceCopy SurfaceCopy;
	void UpdateSurfaceCopy();

	//sun values before
	void EvenContactShadows(UWorld& World);
	void RestoreContactShadows();
	TMap<TWeakObjectPtr<ULightComponent>, float> Suns;
	double NextSunCheck = 0.0;
	FWinterActorCache* ActorCache = nullptr;

	FTSTicker::FDelegateHandle TickerHandle;
};

//warm machines
class WINTERFACTORY_API FWinterGroundMap
{
public:
	~FWinterGroundMap();

	//active check
	bool IsRunning() const { return bRunning; }

	//shared actor cache
	void SetActorCache(FWinterActorCache* InCache) { ActorCache = InCache; }

	//start / apply settings
	void Start(UWorld& World, const FWinterSettings& Settings);

	//stop
	void Stop();

	//texture for the decal
	UTexture* GetHeatTexture() const;

private:
	//map around the camera
	struct FGrid
	{
		int32 Size = 0;
		float CellCm = 0.0f;
		FIntPoint Origin = FIntPoint::ZeroValue;           //lower left cell
		FIntPoint UploadedOrigin = FIntPoint::ZeroValue;   //lower left cell in texture
		TArray<float> Cells;
		TStrongObjectPtr<UTexture2D> Texture;
		bool bPlaced = false;
		bool bUploaded = false;
		bool bDirty = false;

		bool IsMade() const { return Size > 0; }
		bool Make(int32 InSize, float InCellCm);
		void Unmake();
		float SizeCm() const { return Size * CellCm; }

		//move map with camera
		bool Recenter(const FVector2D& CenterCm, int32 SnapCells, int32 MarginCells);

		//cells to texture
		void Upload();
	};

	//tracked machine
	struct FMachine
	{
		TWeakObjectPtr<AFGBuildableFactory> Actor;
		FVector2D Center = FVector2D::ZeroVector;
		FVector2D Extent = FVector2D::ZeroVector;
		float MarginCm = 300.0f;
		float Heat = 0.0f;
		bool bProducing = false;
	};

	bool Tick(float DeltaTime);

	//find machines, a little each tick
	void StartMachineScan(const FVector2D& CameraCm);
	void StepMachineScan(UWorld& World);
	void ForgetMachines();
	//still to look at, and the list being built
	TArray<TWeakObjectPtr<AFGBuildableFactory>> Unlooked;
	struct FFound
	{
		FMachine Machine;
		int32 Old = INDEX_NONE;
	};
	TArray<FFound> Found;
	TMap<TWeakObjectPtr<const AFGBuildableFactory>, int32> Known;
	FVector2D ScanFrom = FVector2D::ZeroVector;
	bool bScanning = false;
	bool bSameMachines = true;
	//warm + cool ground
	void UpdateHeat(float Seconds, const FVector2D& CameraCm);

	//map position to material
	void PushParameters(bool bForce);

	bool bRunning = false;
	bool bWarmMachines = false;
	TWeakObjectPtr<UWorld> WorldPtr;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	FTSTicker::FDelegateHandle TickerHandle;

	FGrid Heat;

	TArray<FMachine> Machines;
	bool bHeatSettled = false;
	bool bHeatActive = false;   //any ground warm

	//next update times
	double NextScan = 0.0;
	double NextHeat = 0.0;
	double LastHeat = 0.0;
	double NextUpload = 0.0;

	//last sent
	FLinearColor PushedHeat = FLinearColor(-1.0f, -1.0f, -1.0f, -1.0f);
	FWinterActorCache* ActorCache = nullptr;
};

//footprints
class WINTERFACTORY_API FWinterImprints
{
public:
	~FWinterImprints();

	//active check
	bool IsRunning() const { return bRunning; }

	//shared actor cache
	void SetActorCache(FWinterActorCache* InCache) { ActorCache = InCache; }

	//start / apply settings
	void Start(UWorld& World, const FWinterSettings& Settings);

	//stop
	void Stop();

	//near maps for the decal
	UTexture* GetTexture(int32 Index) const;

	//far map for the decal
	UTexture* GetFarTexture() const;

private:
	//thing that leaves footprints
	struct FMover
	{
		TWeakObjectPtr<AActor> Actor;
		FVector Seen = FVector(1.0e12);
		float SeenYaw = 0.0f;
		//walking player feet
		FVector2D ToeAt[2] = { FVector2D::ZeroVector, FVector2D::ZeroVector };
		bool bToeUp[2] = { true, true };
		float ToeTime = -1.0f;
		//sliding player path
		bool bSliding = false;
		TArray<FVector> SlidePoints;
		TArray<FVector2D> SlideSlopes;
	};

	bool Tick(float DeltaTime);

	//find movers around player
	void FindMovers(UWorld& World, const FVector& Around);

	//first person legs copy
	USkeletalMeshComponent* EnsureStandIn(USkeletalMeshComponent& Source);
	void RemoveStandIns();

	//take picture and add to map
	void Stamp(UWorld& World, const FVector& Around, float Now);

	bool EnsureResources(UWorld& World);

	//near map into far map
	void UpdateFar(UWorld& World, const FVector& Around, float Now);
	//the player left the far window's middle
	bool FarNeedsMove(const FVector& Around) const;
	//stamped since the far map was drawn
	bool bFarStale = false;
	void PushParameters(UWorld& World, float Now);

	bool bRunning = false;
	TWeakObjectPtr<UWorld> WorldPtr;

	//camera below the ground
	TWeakObjectPtr<AActor> CameraActor;
	TWeakObjectPtr<USceneCaptureComponent2D> Capture;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TStrongObjectPtr<UTextureRenderTarget2D> Pictures[3];   //camera depth - 512, 1024, 2048
	int32 PictureHeld = 0;
	double PictureHoldUntil = 0.0;

	//maps
	TStrongObjectPtr<UMaterialInstanceDynamic> CopyMaterial;
	TStrongObjectPtr<UTextureRenderTarget2D> Maps[2];       //R = height, G = time
	TStrongObjectPtr<UMaterialInstanceDynamic> StampMaterial;

	//far map
	TStrongObjectPtr<UTextureRenderTarget2D> FarMap;        //R = height, G = time + coverage
	TStrongObjectPtr<UTextureRenderTarget2D> FarScratch;
	TStrongObjectPtr<UMaterialInstanceDynamic> FarMaterial;
	FVector2D FarCorner = FVector2D::ZeroVector;
	bool bHasFarWindow = false;
	double NextFar = 0.0;
	TArray<FMover> Movers;

	//legs copies
	TMap<TWeakObjectPtr<USkeletalMeshComponent>, TWeakObjectPtr<USkeletalMeshComponent>> StandIns;
	FTSTicker::FDelegateHandle TickerHandle;

	int32 Front = 0;                           //last written map
	bool bStamped = false;
	FVector2D Corner = FVector2D::ZeroVector;  //map corner [cm]
	bool bHasWindow = false;
	float Lifetime = 150.0f;
	double Epoch = 0.0;
	double NextFind = 0.0;
	double LastStamp = 0.0;
	double NextPush = 0.0;
	FWinterActorCache* ActorCache = nullptr;
};

//clear patterns
class WINTERFACTORY_API FWinterPatternMask
{
public:
	~FWinterPatternMask();

	//active check
	bool IsRunning() const { return bRunning; }

	//start
	void Start(UWorld& World, const FWinterSettings& Settings, FWinterStencilMarker* Marker);

	//stop
	void Stop();

	//maps for the decal
	UTexture* GetFarTexture() const;
	UTexture* GetNearTexture() const;

private:
	//copies with + without pattern
	struct FProxySet
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Painted;
		TWeakObjectPtr<UInstancedStaticMeshComponent> Plain;
		int32 Floats = 0;
		uint32 Sum = 0;            //of what the copies hold
	};

	//patterned blocks of one component, painted for the copies
	struct FCopies
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Source;
		TArray<FTransform> Transforms;
		TArray<float> Customs;
		int32 Floats = 0;
		uint32 Sum = 0;
	};

	//look at the blocks, spread over frames
	struct FGather
	{
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Components;
		int32 Next = INDEX_NONE;   //none being looked at
		TArray<FCopies> Found;
		FVector2D Center = FVector2D::ZeroVector;
		double HalfCm = 0.0;
		bool bMoved = false;
		int32 Total = 0;
		int32 ComponentsSeen = 0;
		uint32 Hash = 0;
		double LowestZ = 0.0;
		double HighestZ = 0.0;
	};

	//last check of a component
	struct FComponentLook
	{
		bool bLooked = false;
		int32 Instances = 0;
		int32 Patterned = 0;
		int32 Skipped = 0;
	};

	//map level
	struct FLevel
	{
		double HalfCm = 0.0;       //half size
		double RecenterCm = 0.0;   //distance before moving
		double SnapCm = 0.0;       //grid snap
		FVector2D Center = FVector2D::ZeroVector;
		bool bHasWindow = false;
		FVector2D Origin = FVector2D::ZeroVector;   //map corner [cm]
		bool bOnGpu = false;
		float TopZ = 0.0f;         //capture height
		TStrongObjectPtr<UTextureRenderTarget2D> Mask;
		TStrongObjectPtr<UMaterialInstanceDynamic> Diff;
		TArray<double> Due;        //planned captures
	};

	//map being taken
	struct FShot
	{
		int32 Level = INDEX_NONE;   //none being taken
		int32 Picture = 0;
		FVector2D Center = FVector2D::ZeroVector;
		float HeightCm = 0.0f;
		float DepthCm = 0.0f;
	};

	bool Tick(float DeltaTime);

	//move maps with player
	void UpdateWindows(const FVector& Center, double Now);

	//find patterned blocks, some a frame
	void StartGather();
	void StepGather();
	void FinishGather();

	//remake copies, some a frame
	void StepUploads();
	void PlanCaptures();

	void RunDueCaptures(double Now);
	//textures or shaders not ready
	bool IsStillLoading();

	//next picture
	void TakePicture();

	bool EnsureTargets();
	bool EnsureCapture();
	FProxySet* FindOrMakeProxies(UInstancedStaticMeshComponent& Source);
	UInstancedStaticMeshComponent* MakeProxy(AActor& Owner, UInstancedStaticMeshComponent& Source, bool bPainted);
	void RenderInto(AActor* Owner, UTextureRenderTarget2D* Target);
	void PushParameters();

	bool bRunning = false;
	FWinterStencilMarker* Marker = nullptr;
	TMap<TObjectKey<UInstancedStaticMeshComponent>, FComponentLook> Looks;
	TMap<TObjectKey<UInstancedStaticMeshComponent>, FProxySet> Proxies;
	FGather Gather;
	TArray<FCopies> Uploads;       //copies waiting to be filled
	TSet<TWeakObjectPtr<UTexture>> PatternTextures;
	TWeakObjectPtr<UWorld> WorldPtr;

	//copies + capture
	TWeakObjectPtr<AActor> PaintedActor;
	TWeakObjectPtr<AActor> PlainActor;
	TWeakObjectPtr<AActor> CameraActor;
	TWeakObjectPtr<USceneCaptureComponent2D> Capture;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TStrongObjectPtr<UTextureRenderTarget2D> PaintedTarget;
	TStrongObjectPtr<UTextureRenderTarget2D> PlainTarget;
	TStrongObjectPtr<UTextureRenderTarget2D> DepthTarget;

	FLevel Levels[2];             //0 = fine, 1 = wide
	bool bFarMoved = false;
	bool bHavePatterns = false;
	float CaptureHeightCm = 0.0f;
	float CaptureDepthCm = 0.0f;
	uint32 LastHash = 0;
	double NextRebuild = 0.0;
	double NextLook = 0.0;        //next look at the window and the blocks
	FShot Shot;
	FTSTicker::FDelegateHandle TickerHandle;
};
