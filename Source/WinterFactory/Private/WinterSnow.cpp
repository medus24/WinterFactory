#include "WinterSnow.h"
#include "Algo/AnyOf.h"
#include "WinterMoverSnow.h"
#include "WinterRainMap.h"
#include "Camera/PlayerCameraManager.h"
#include "Creature/FGCreature.h"
#include "FGCharacterPlayer.h"
#include "FGItemPickup.h"
#include "FGVehicle.h"
#include "Resources/FGResourceNodeBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "AnimationRuntime.h"
#include "UObject/UnrealType.h"
#include "Components/DecalComponent.h"
#include "Components/MeshComponent.h"
#include "Engine/DecalActor.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "FoliageInstancedStaticMeshComponent.h"
#include "FoliageType.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "UObject/UObjectHash.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"
#include "Buildables/FGBuildableFactory.h"
#include "Buildables/FGBuildableGenerator.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "AbstractInstanceManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Math/OrthoMatrix.h"
#include "Engine/StaticMeshActor.h"
#include "InstancedFoliageActor.h"
#include "FGCliffActor.h"
#include "WinterCore.h"
#include "WinterBuildings.h"

namespace
{
	//range of decal snow
	constexpr double HalfExtent = 3000000.0;

	//camera distance to move box
	constexpr double FollowStep = 100000.0;

	//player check interval
	constexpr double PlayerScanSeconds = 0.5;

	//snow textures (ficsmas)
	const TCHAR* const RealSnowNormalPath = WinterGame::SnowNormalTexture;
	const TCHAR* const RealSnowMaskPath = WinterGame::SnowMaskTexture;
	const FName RealSnowNormalParameter(TEXT("GameSnowNormal"));
	const FName RealSnowMaskParameter(TEXT("GameSnowMask"));
	const FName CoverRoofParameter(TEXT("CoverRoofMap"));
	const FName WallMapParameter(TEXT("WallMap"));
	const FName WallIndexParameter(TEXT("WallIndex"));
	const FName CoverTileParameters[4] = {FName(TEXT("CoverTile0")), FName(TEXT("CoverTile1")), FName(TEXT("CoverTile2")), FName(TEXT("CoverTile3"))};
	const FName ImprintParameters[2] = { FName(TEXT("ImprintMapA")), FName(TEXT("ImprintMapB")) };
	const FName ImprintFarParameter(TEXT("ImprintFarMap"));
	const FName GroundPatternParameter(TEXT("GroundPatternTex"));
	const FName GroundPatternNearParameter(TEXT("GroundPatternNearTex"));
	const FName GroundHeatParameter(TEXT("GroundHeatTex"));
	const TCHAR* const SnowCollectionPath = WinterGame::ModCollection;
	constexpr float KeepTexturesResidentSeconds = 24.0f * 60.0f * 60.0f;

	
	FString InstanceNameFor(const FWinterSettings& Settings)
	{
		FString Name = Settings.bFlatSnow ? TEXT("MI_DecalFlat") : TEXT("MI_Decal");
		if (!Settings.bSkyHide)
		{
			Name += TEXT("_NoHide");
		}
		return Name;
	}

	//makes every mesh root component
	void GiveMeshesTheFlag(AActor& Root, TArray<TWeakObjectPtr<UMeshComponent>>& Changed)
	{
		TArray<AActor*> Actors;
		Actors.Add(&Root);
		Root.GetAttachedActors(Actors, false, true);
		TArray<UMeshComponent*> Meshes;
		for (AActor* Owner : Actors)
		{
			Meshes.Reset();
			Owner->GetComponents<UMeshComponent>(Meshes);
			for (UMeshComponent* Mesh : Meshes)
			{
				if (IsValid(Mesh) && Mesh->IsRegistered() && !Mesh->bReceivesDecals)
				{
					Mesh->SetReceivesDecals(true);
					Changed.AddUnique(Mesh);
				}
			}
		}
	}

	//reset flag
	void TakeTheFlagBack(TArray<TWeakObjectPtr<UMeshComponent>>& Changed)
	{
		for (const TWeakObjectPtr<UMeshComponent>& Weak : Changed)
		{
			if (UMeshComponent* Mesh = Weak.Get())
			{
				if (IsValid(Mesh) && Mesh->bReceivesDecals)
				{
					Mesh->SetReceivesDecals(false);
				}
			}
		}
		Changed.Reset();
	}

	//spots on pioneer that get snow
	struct FBodySpot
	{
		const TCHAR* Bone;
		FVector Point;
		float Radius;
		float HalfDepth;
	};
	const FBodySpot BodySpots[3] = {
		{ WinterGame::PlayerShoulderBones[0], FVector(18.3, -2.6, 148.0), 13.0f, 13.0f },
		{ WinterGame::PlayerShoulderBones[1], FVector(-18.3, -2.6, 148.0), 13.0f, 13.0f },
		{ WinterGame::PlayerBackBone, FVector(0.0, -11.0, 152.0), 17.0f, 14.0f },
	};
	constexpr int32 HeadSpot = 3;
	constexpr float HeadRadiusFactor = 1.25f;
	constexpr int32 BodyMark = 0;
	constexpr int32 HelmetMarkBit = 128;
	constexpr int32 CreatureMarkBit = 32;

	constexpr double NaturalScanSeconds = 0.5;
	//time budget per frame
	constexpr double NaturalBudget = 0.0004;
	//new actors, sometimes all
	constexpr int32 NaturalFullEvery = 8;
	const FName SurfaceCopyParameter(TEXT("SurfaceCopy"));
	const FName PlayerPassParameter(TEXT("PlayerPass"));

	//looked up once per class
	const FObjectPropertyBase* PartProperty(const UClass* Class, const TCHAR* Name)
	{
		static TMap<TPair<TObjectKey<UClass>, const void*>, const FObjectPropertyBase*> Found;
		const TPair<TObjectKey<UClass>, const void*> Key(Class, Name);
		if (const FObjectPropertyBase* const* Known = Found.Find(Key))
		{
			return *Known;
		}
		return Found.Add(Key, FindFProperty<FObjectPropertyBase>(Class, FName(Name)));
	}

	template <typename TComponent>
	TComponent* PlayerPart(const AActor& Character, const TCHAR* Name)
	{
		const FObjectPropertyBase* Property = PartProperty(Character.GetClass(), Name);
		return Property ? Cast<TComponent>(Property->GetObjectPropertyValue_InContainer(&Character)) : nullptr;
	}

	//only body + helmet get snow
	void SetPlayerDecalFlags(AActor& Character, const UMeshComponent* Body, const UMeshComponent* Helmet, TMap<TWeakObjectPtr<UMeshComponent>, bool>& Changed)
	{
		TArray<AActor*> Actors;
		Actors.Add(&Character);
		Character.GetAttachedActors(Actors, false, true);
		TArray<UMeshComponent*> Meshes;
		for (AActor* Owner : Actors)
		{
			if (Owner != &Character && Owner->IsA<AFGVehicle>())
			{
				continue;
			}
			Meshes.Reset();
			Owner->GetComponents<UMeshComponent>(Meshes);
			for (UMeshComponent* Mesh : Meshes)
			{
				const bool bWanted = Mesh && (Mesh == Body || Mesh == Helmet);
				if (IsValid(Mesh) && Mesh->IsRegistered() && static_cast<bool>(Mesh->bReceivesDecals) != bWanted)
				{
					if (!Changed.Contains(Mesh))
					{
						Changed.Add(Mesh, !bWanted);
					}
					Mesh->SetReceivesDecals(bWanted);
				}
			}
		}
	}

	void RestoreDecalFlags(TMap<TWeakObjectPtr<UMeshComponent>, bool>& Changed)
	{
		for (const TPair<TWeakObjectPtr<UMeshComponent>, bool>& Pair : Changed)
		{
			if (UMeshComponent* Mesh = Pair.Key.Get())
			{
				Mesh->SetReceivesDecals(Pair.Value);
			}
		}
		Changed.Reset();
	}

	//clean up
	void ForgetGoneMeshes(TMap<TWeakObjectPtr<UMeshComponent>, bool>& Changed)
	{
		for (auto It = Changed.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
	}

	void ForgetGoneMeshes(TArray<TWeakObjectPtr<UMeshComponent>>& Changed)
	{
		Changed.RemoveAll([](const TWeakObjectPtr<UMeshComponent>& Weak) { return !Weak.IsValid(); });
	}
}

FWinterSnowDecal::~FWinterSnowDecal()
{
	FWorldDelegates::LevelAddedToWorld.Remove(LevelHandle);
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
}

//start
void FWinterSnowDecal::Start(UWorld& World, const FWinterSettings& Settings)
{
	if (bRunning)
	{
		Apply(Settings);
		return;
	}

	FString Name;
	UMaterialInstanceDynamic* Material = MakeMaterial(World, Settings, Name);
	if (!Material)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("Snow decal: no material, the decal is not running"));
		return;
	}

	ADecalActor* NewActor = SpawnBox(World, *Material);
	if (!NewActor)
	{
		UE_LOG(LogWinterFactory, Error, TEXT("Snow decal: could not spawn the decal actor"));
		return;
	}

	WorldPtr = &World;
	Actor = NewActor;
	Instance.Reset(Material);
	ActiveName = Name;
	bTexturesSet = false;
	bRealSnowSet = false;
	bWantRealSnow = Settings.bRealSnowTexture;
	bSnowPlayers = Settings.bSnowPlayers;
	bSnowCreatures = Settings.bSnowCreatures;
	bPlaced = false;
	NextPlayerScan = 0.0;
	ChangedPlayers.Reset();
	ChangedCreatures.Reset();
	PlayerSnow.Reset();
	PlayerMarks.Reset();
	CreatureMarks.Reset();
	//tags kept from a pause, unless the list changed
	if (!bPaused)
	{
		NaturalTags.Reset();
	}
	else if (FlatMask != FlatMaskOf(Settings) || !Settings.bFlatSnow)
	{
		RestoreNatural();
	}
	bPaused = false;
	PendingNatural.Reset();
	NaturalLevels.Reset();
	NaturalFound.Reset();
	NaturalDone.Reset();
	NaturalLooks = 0;
	NextSunCheck = 0.0;
	NextNaturalScan = 0.0;
	NaturalIdleScans = 0;
	MeshKinds.Reset();
	PlainClasses.Reset();
	FlatMask = FlatMaskOf(Settings);
	PlayerInstance.Reset();
	PlayerName.Reset();
	bFlatSnow = Settings.bFlatSnow;
	PendingFoliage.Reset();
	QueuedFoliage.Reset();
	FWorldDelegates::LevelAddedToWorld.Remove(LevelHandle);
	LevelHandle = FWorldDelegates::LevelAddedToWorld.AddRaw(this, &FWinterSnowDecal::OnLevelAdded);
	PatchFoliageTypes();
	QueueLoadedFoliage(World);
	bRunning = true;
	Written.Reset();
	Collection.Reset();
	MakePlayerMaterial(Settings);
	MakeGlassMaterial(Settings);
	UpdateSurfaceCopy();
	ApplyTextures(bWantRealSnow);
	WriteParameters(Settings);
	Tick(0.0f);

	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterSnowDecal::Tick), 0.0f);
	}
}

//huge decal box
ADecalActor* FWinterSnowDecal::SpawnBox(UWorld& World, UMaterialInterface& Material)
{
	ADecalActor* NewActor = World.SpawnActorDeferred<ADecalActor>(ADecalActor::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	UDecalComponent* Decal = NewActor ? NewActor->GetDecal() : nullptr;
	if (!NewActor || !Decal)
	{
		if (NewActor)
		{
			NewActor->Destroy();
		}
		return nullptr;
	}
	NewActor->SetActorTickEnabled(false);
	NewActor->SetActorEnableCollision(false);
	Decal->SetMobility(EComponentMobility::Movable);
	Decal->SetDecalMaterial(&Material);
	Decal->DecalSize = FVector(HalfExtent);
	Decal->SetFadeScreenSize(0.0f);
	Decal->SortOrder = 0;
	NewActor->FinishSpawning(FTransform::Identity);
	return NewActor;
}

void FWinterSnowDecal::SetPresence(const float Value)
{
	const bool bWasShown = Presence > 0.0f;
	Presence = Value;
	if (!bRunning)
	{
		return;
	}
	WriteScalar(FName(TEXT("SnowPresence")), Presence);
	if (bWasShown != (Presence > 0.0f))
	{
		ShowBox();
	}
}

void FWinterSnowDecal::ShowBox()
{
	if (ADecalActor* Shown = Actor.Get())
	{
		Shown->SetActorHiddenInGame(Presence <= 0.0f);
	}
}

//material for the settings
UMaterialInstanceDynamic* FWinterSnowDecal::MakeMaterial(UWorld& World, const FWinterSettings& Settings, FString& OutName) const
{
	OutName = InstanceNameFor(Settings);
	const FString Path = FString::Printf(TEXT("/WinterFactory/Materials/%s.%s"), *OutName, *OutName);
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Base)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("Snow decal: the material '%s' could not be loaded"), *Path);
		return nullptr;
	}
	return UMaterialInstanceDynamic::Create(Base, &World);
}

//apply settings
void FWinterSnowDecal::Apply(const FWinterSettings& Settings)
{
	UWorld* World = WorldPtr.Get();
	ADecalActor* DecalActor = Actor.Get();
	UDecalComponent* Decal = DecalActor ? DecalActor->GetDecal() : nullptr;
	if (!bRunning || !World || !Decal)
	{
		return;
	}

	const FString Wanted = InstanceNameFor(Settings);
	if (Wanted != ActiveName)
	{
		FString Name;
		if (UMaterialInstanceDynamic* Material = MakeMaterial(*World, Settings, Name))
		{
			Decal->SetDecalMaterial(Material);
			Instance.Reset(Material);
			ActiveName = Name;
			bTexturesSet = false;
			bRealSnowSet = false;
		}
	}
	bWantRealSnow = Settings.bRealSnowTexture;
	MakePlayerMaterial(Settings);
	MakeGlassMaterial(Settings);
	ApplyTextures(bWantRealSnow);
	WriteParameters(Settings);

	//flat snow list changed, mark again
	if (FlatMask != FlatMaskOf(Settings))
	{
		FlatMask = FlatMaskOf(Settings);
		RestoreNatural();
		PlainClasses.Reset();
	}

	//flat snow exemptions
	if (bFlatSnow != Settings.bFlatSnow)
	{
		bFlatSnow = Settings.bFlatSnow;
		if (!bFlatSnow)
		{
			RestoreMarks(CreatureMarks);
		}
		//the walk starts over either way
		RestoreNatural();
		UpdateSurfaceCopy();
		ApplyTextures(bWantRealSnow);
		NextPlayerScan = 0.0;
	}

	//settings
	if (bSnowPlayers != Settings.bSnowPlayers)
	{
		bSnowPlayers = Settings.bSnowPlayers;
		RestorePlayers();
		NextPlayerScan = 0.0;
	}
	if (bSnowCreatures != Settings.bSnowCreatures)
	{
		bSnowCreatures = Settings.bSnowCreatures;
		if (!bSnowCreatures)
		{
			RestoreCreatures();
		}
		NextPlayerScan = 0.0;
	}
}

//stop + return to default
void FWinterSnowDecal::Stop()
{
	Halt();
	RestoreNatural();
	bPaused = false;
}

//weather away: nothing runs, the tags stay for next time
void FWinterSnowDecal::Pause()
{
	if (!bRunning)
	{
		return;
	}
	Halt();
	//the next walk starts over
	PendingNatural.Reset();
	NaturalLevels.Reset();
	NaturalFound.Reset();
	NaturalDone.Reset();
	NaturalLooks = 0;
	NextNaturalScan = 0.0;
	bPaused = true;
}

//the tags change nothing only while the sun matches
void FWinterSnowDecal::KeepPaused(UWorld& World)
{
	const double Now = FPlatformTime::Seconds();
	if (bPaused && !NaturalTags.IsEmpty() && Now >= NextSunCheck)
	{
		NextSunCheck = Now + 1.0;
		EvenContactShadows(World);
	}
}

void FWinterSnowDecal::Halt()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	FWorldDelegates::LevelAddedToWorld.Remove(LevelHandle);
	LevelHandle.Reset();
	PendingFoliage.Reset();
	QueuedFoliage.Reset();
	MoverSnow.Clear(GetParameters());
	RestorePlayers();
	RestoreCreatures();

	if (ADecalActor* DecalActor = Actor.Get())
	{
		if (IsValid(DecalActor))
		{
			DecalActor->Destroy();
		}
	}
	Actor.Reset();
	Instance.Reset();
	SurfaceCopy.Stop();
	PlayerInstance.Reset();
	PlayerName.Reset();
	GlassInstance.Reset();
	WorldPtr.Reset();
	bRunning = false;
	bTexturesSet = false;
	bRealSnowSet = false;
	ActiveName.Reset();
}

//stop, world is going away
void FWinterSnowDecal::Shutdown()
{
	bPaused = false;
	PendingFoliage.Reset();
	QueuedFoliage.Reset();
	ChangedPlayers.Reset();
	ChangedCreatures.Reset();
	PlayerSnow.Reset();
	PlayerMarks.Reset();
	CreatureMarks.Reset();
	NaturalTags.Reset();
	Suns.Reset();
	PendingNatural.Reset();
	NaturalLevels.Reset();
	NaturalFound.Reset();
	Stop();
}

//the map of the cover beside walls
void FWinterSnowDecal::SetWallTextures(UTexture* Walls, UTexture* Index)
{
	if (WallTexture.Get() == Walls && WallIndexTexture.Get() == Index)
	{
		return;
	}
	WallTexture = Walls;
	WallIndexTexture = Index;
	bTexturesSet = false;
	ApplyTextures(bWantRealSnow);
}

//textures from other features
void FWinterSnowDecal::SetCoverTextures(const FWinterRainMap& Cover)
{
	UTexture* NewRoofMap = Cover.GetWideMap();
	bool bSame = RoofTexture.Get() == NewRoofMap;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		bSame = bSame && TerrainTextures[Index].Get() == Cover.GetGroundTile(Index);
	}
	if (bSame)
	{
		return;
	}
	RoofTexture = NewRoofMap;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		TerrainTextures[Index] = Cover.GetGroundTile(Index);
	}
	bTexturesSet = false;
	ApplyTextures(bWantRealSnow);
}

void FWinterSnowDecal::SetGroundTextures(UTexture* NewImprintA, UTexture* NewImprintB, UTexture* NewImprintFar, UTexture* NewHeatTexture, UTexture* NewPatternTexture, UTexture* NewPatternNearTexture)
{
	if (ImprintTextures[0].Get() == NewImprintA && ImprintTextures[1].Get() == NewImprintB && ImprintFarTexture.Get() == NewImprintFar && HeatTexture.Get() == NewHeatTexture && PatternTexture.Get() == NewPatternTexture && PatternNearTexture.Get() == NewPatternNearTexture)
	{
		return;
	}
	ImprintTextures[0] = NewImprintA;
	ImprintTextures[1] = NewImprintB;
	ImprintFarTexture = NewImprintFar;
	HeatTexture = NewHeatTexture;
	PatternTexture = NewPatternTexture;
	PatternNearTexture = NewPatternNearTexture;
	bTexturesSet = false;
	ApplyTextures(bWantRealSnow);
}

//every frame
bool FWinterSnowDecal::Tick(float DeltaTime)
{
	UWorld* World = WorldPtr.Get();
	ADecalActor* DecalActor = Actor.Get();
	if (!bRunning || !World || !IsValid(DecalActor))
	{
		return true;
	}

	const APlayerController* Controller = GEngine ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (!Camera)
	{
		return true;
	}

	//box follows camera
	const FVector Location = Camera->GetCameraLocation();
	if (!bPlaced || FVector::DistSquared(Location, DecalActor->GetActorLocation()) >= FollowStep * FollowStep)
	{
		DecalActor->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
		bPlaced = true;
	}

	//snow on movers
	if (UMaterialParameterCollectionInstance* Parameters = GetParameters())
	{
		MoverSnow.Update(*World, Location, DeltaTime, *Parameters, true, bSnowCreatures, bSnowPlayers);
	}

	//player + creatures
	const double PlayerNow = FPlatformTime::Seconds();
	if (PlayerNow >= NextPlayerScan)
	{
		NextPlayerScan = PlayerNow + PlayerScanSeconds;
		ScanPlayers(*World);
		if (bSnowCreatures)
		{
			ScanCreatures(*World);
		}
	}
	//finds new foliage, and with flat snow the plain snow things
	if (!NaturalLevels.IsEmpty())
	{
		StepNaturalScan();
	}
	else if (PlayerNow >= NextNaturalScan)
	{
		StartNaturalScan(*World, Location);
	}

	if (bFlatSnow)
	{
		//follow render size
		if (SurfaceCopy.Tick())
		{
			bTexturesSet = false;
			ApplyTextures(bWantRealSnow);
		}
		if (PlayerNow >= NextSunCheck)
		{
			NextSunCheck = PlayerNow + 1.0;
			EvenContactShadows(*World);
		}
	}

	if (bSortFoliage)
	{
		bSortFoliage = false;
		SortFoliage(Location);
	}
	while (!PendingFoliage.IsEmpty() && WinterAskFrame(EWinterWork::Foliage, WinterShare::Foliage))
	{
		TWeakObjectPtr<UFoliageInstancedStaticMeshComponent> Weak = PendingFoliage.Pop(EAllowShrinking::No);
		QueuedFoliage.Remove(Weak);
		UFoliageInstancedStaticMeshComponent* Component = Weak.Get();
		if (Component && IsValid(Component) && Component->IsRegistered() && !Component->bReceivesDecals)
		{
			//plain snow tag first, so one rebuild covers both
			const UStaticMesh* Mesh = Component->GetStaticMesh();
			if (bFlatSnow && Mesh && !KeepsFlat(KindOfMesh(Mesh)) && !NaturalTags.Contains(Component))
			{
				NaturalTags.Add(Component, Component->bCastContactShadow);
				Component->bCastContactShadow = false;
			}
			Component->SetReceivesDecals(true);   //rebuilds the proxy
			WinterUseFrame(WinterShare::Foliage);
		}
	}

	//the plain snow's tag, a few per frame
	while (!PendingNatural.IsEmpty() && WinterAskFrame(EWinterWork::Natural, WinterShare::NaturalTag))
	{
		UPrimitiveComponent* Component = PendingNatural.Pop(EAllowShrinking::No).Get();
		if (bFlatSnow && Component && IsValid(Component) && Component->IsRegistered() && !NaturalTags.Contains(Component))
		{
			TagNatural(NaturalTags, *Component);
			WinterUseFrame(WinterShare::NaturalTag);
		}
	}
	return true;
}

//settings -> material
void FWinterSnowDecal::WriteParameters(const FWinterSettings& Settings)
{
	WriteScalar(FName(TEXT("SnowPresence")), Presence);
	ShowBox();

	//set texture
	WriteScalar(FName(TEXT("SnowTextureAmount")), Settings.SnowTexture);
	WriteScalar(FName(TEXT("RealSnowAmount")), bWantRealSnow && bRealSnowSet ? 1.0f : 0.0f);

	//cover maps
	WriteScalar(FName(TEXT("SkyHide")), Settings.bSkyHide ? 1.0f : 0.0f);
	WriteScalar(FName(TEXT("SkyLow")), Settings.SkyLow);
	WriteScalar(FName(TEXT("SkyHigh")), Settings.SkyHigh);
	WriteScalar(FName(TEXT("SkyPatch")), Settings.SkyPatch);
	WriteScalar(FName(TEXT("SkyGrain")), Settings.SkyGrain);
	WriteScalar(FName(TEXT("CoverRange")), Settings.SkyHistoryRange * 100.0f);
}

//only write changes
UMaterialParameterCollectionInstance* FWinterSnowDecal::GetParameters()
{
	UWorld* World = WorldPtr.Get();
	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, SnowCollectionPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("Material parameter collection '%s' could not be loaded: the snow's settings have no effect"), SnowCollectionPath);
			return nullptr;
		}
		Collection = Asset;
	}
	return World ? World->GetParameterCollectionInstance(Asset) : nullptr;
}

void FWinterSnowDecal::WriteScalar(const FName Name, const float Value)
{
	if (const float* Last = Written.Find(Name))
	{
		if (FMath::IsNearlyEqual(*Last, Value, 0.0005f))
		{
			return;
		}
	}

	if (UMaterialParameterCollectionInstance* Parameters = GetParameters())
	{
		Parameters->SetScalarParameterValue(Name, Value);
		Written.Add(Name, Value);
	}
}

void FWinterSnowDecal::ApplyTextures(const bool bWantReal)
{
	if (!bRunning || !Instance.IsValid())
	{
		return;
	}
	UMaterialInstanceDynamic* const Materials[] = { Instance.Get(), PlayerInstance.Get(), GlassInstance.Get() };

	//feature maps, else placeholder
	if (!bTexturesSet)
	{
		const auto Give = [&Materials](const FName Parameter, UTexture* Wanted)
		{
			for (UMaterialInstanceDynamic* Material : Materials)
			{
				UTexture* Texture = Wanted;
				if (Material && !Texture && Material->Parent)
				{
					Material->Parent->GetTextureParameterValue(FHashedMaterialParameterInfo(Parameter), Texture);
				}
				if (Material && Texture)
				{
					Material->SetTextureParameterValue(Parameter, Texture);
				}
			}
		};
		Give(CoverRoofParameter, RoofTexture.Get());
		Give(WallMapParameter, WallTexture.Get());
		Give(WallIndexParameter, WallIndexTexture.Get());
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Give(CoverTileParameters[Index], TerrainTextures[Index].Get());
		}
		Give(ImprintParameters[0], ImprintTextures[0].Get());
		Give(ImprintParameters[1], ImprintTextures[1].Get());
		Give(ImprintFarParameter, ImprintFarTexture.Get());
		Give(GroundHeatParameter, HeatTexture.Get());
		Give(GroundPatternParameter, PatternTexture.Get());
		Give(GroundPatternNearParameter, PatternNearTexture.Get());
		Give(SurfaceCopyParameter, SurfaceCopy.GetTexture());
		bTexturesSet = true;
	}

	//game snow textures
	if (bWantReal && !bRealSnowSet)
	{
		UTexture* Normal = LoadObject<UTexture>(nullptr, RealSnowNormalPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		UTexture* Mask = LoadObject<UTexture>(nullptr, RealSnowMaskPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (Normal && Mask)
		{
			for (UMaterialInstanceDynamic* Material : Materials)
			{
				if (Material)
				{
					Material->SetTextureParameterValue(RealSnowNormalParameter, Normal);
					Material->SetTextureParameterValue(RealSnowMaskParameter, Mask);
				}
			}
			Normal->SetForceMipLevelsToBeResident(KeepTexturesResidentSeconds);
			Mask->SetForceMipLevelsToBeResident(KeepTexturesResidentSeconds);
			bRealSnowSet = true;
		}
		else if (!bWarnedRealSnow)
		{
			bWarnedRealSnow = true;
			UE_LOG(LogWinterFactory, Warning, TEXT("Snow decal: the game's snow textures could not be loaded (normal map %s, mask %s)"), Normal ? TEXT("ok") : TEXT("MISSING"), Mask ? TEXT("ok") : TEXT("MISSING"));
		}
	}
}

//new foliage receives decals
int32 FWinterSnowDecal::PatchFoliageTypes()
{
	int32 Patched = 0;
	ForEachObjectOfClass(UFoliageType::StaticClass(), [&Patched](UObject* Object)
	{
		UFoliageType* Type = Cast<UFoliageType>(Object);
		if (Type && IsValid(Type) && !Type->bReceivesDecals)
		{
			Type->bReceivesDecals = true;
			++Patched;
		}
	}, true);
	return Patched;
}

//this actor's foliage that takes no snow yet
void FWinterSnowDecal::QueueFoliage(const AActor& Owner)
{
	TInlineComponentArray<UFoliageInstancedStaticMeshComponent*> Foliage;
	Owner.GetComponents(Foliage);
	for (UFoliageInstancedStaticMeshComponent* Component : Foliage)
	{
		if (Component && IsValid(Component) && Component->IsRegistered() && !Component->bReceivesDecals)
		{
			bool bQueued = false;
			QueuedFoliage.Add(Component, &bQueued);
			if (!bQueued)
			{
				PendingFoliage.Add(Component);
			}
		}
	}
}

void FWinterSnowDecal::QueueLoadedFoliage(UWorld& World)
{
	ForEachObjectOfClass(AInstancedFoliageActor::StaticClass(), [this, &World](UObject* Object)
	{
		const AActor* Owner = Cast<AActor>(Object);
		if (Owner && IsValid(Owner) && Owner->GetWorld() == &World)
		{
			QueueFoliage(*Owner);
		}
	}, true);
	bSortFoliage = true;
}

void FWinterSnowDecal::SortFoliage(const FVector& From)
{
	TArray<TPair<double, TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>>> Sorted;
	Sorted.Reserve(PendingFoliage.Num());
	for (const TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>& Weak : PendingFoliage)
	{
		const UFoliageInstancedStaticMeshComponent* Component = Weak.Get();
		const double Distance = Component ? FVector::DistSquared(Component->Bounds.Origin, From) : 0.0;
		Sorted.Add({ Distance, Weak });
	}
	Sorted.Sort([](const TPair<double, TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>>& A, const TPair<double, TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>>& B) { return A.Key > B.Key; });
	PendingFoliage.Reset();
	for (const TPair<double, TWeakObjectPtr<UFoliageInstancedStaticMeshComponent>>& Pair : Sorted)
	{
		PendingFoliage.Add(Pair.Value);
	}
}

//streamed in foliage does not wait for the walk
void FWinterSnowDecal::OnLevelAdded(ULevel* Level, UWorld* World)
{
	if (!bRunning || !Level || World != WorldPtr.Get())
	{
		return;
	}
	PatchFoliageTypes();
	for (const AActor* Owner : Level->Actors)
	{
		if (Owner && IsValid(Owner) && Owner->IsA<AInstancedFoliageActor>())
		{
			QueueFoliage(*Owner);
		}
	}
}

//snow on players
void FWinterSnowDecal::ScanPlayers(UWorld& World)
{
	ForgetGoneMeshes(ChangedPlayers);
	for (auto It = PlayerMarks.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = PlayerSnow.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	
	const auto ProcessPlayer = [this, &World](AFGCharacterPlayer* Character)
	{
		if (!Character || !IsValid(Character) || Character->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Character->GetWorld() != &World)
		{
			return;
		}
		USkeletalMeshComponent* Body = PlayerPart<USkeletalMeshComponent>(*Character, WinterGame::PlayerBodyProperty);
		UStaticMeshComponent* Helmet = PlayerPart<UStaticMeshComponent>(*Character, WinterGame::PlayerHelmetProperty);
		const bool bWanted = bSnowPlayers && PlayerInstance.IsValid();

		//snow only with the mark
		const bool bBody = bWanted && Body && Body->IsRegistered() && MarkMesh(PlayerMarks, *Body, BodyMark);
		const bool bHelmet = bWanted && Helmet && Helmet->IsRegistered() && Helmet->GetStaticMesh() && MarkMesh(PlayerMarks, *Helmet, HelmetMarkBit);
		SetPlayerDecalFlags(*Character, bBody ? Body : nullptr, bHelmet ? Helmet : nullptr, ChangedPlayers);

		if (!bBody && !bHelmet)
		{
			if (FPlayerSnow* Snow = PlayerSnow.Find(Character))
			{
				RemovePlayerSnow(*Snow);
				PlayerSnow.Remove(Character);
			}
			return;
		}

		//shoulders + back
		const USkeletalMesh* Mesh = bBody ? Body->GetSkeletalMeshAsset() : nullptr;
		if (Mesh)
		{
			for (int32 Spot = 0; Spot < HeadSpot; ++Spot)
			{
				const FBodySpot& Place = BodySpots[Spot];
				const int32 Bone = Mesh->GetRefSkeleton().FindBoneIndex(FName(Place.Bone));
				if (Bone != INDEX_NONE)
				{
					const FTransform InMesh = FAnimationRuntime::GetComponentSpaceTransformRefPose(Mesh->GetRefSkeleton(), Bone);
					PlaceSpot(*Character, Spot, *Body, FName(Place.Bone), InMesh.InverseTransformPosition(Place.Point), Place.Radius, Place.HalfDepth);
				}
			}
		}

		//head
		if (bHelmet)
		{
			const FBoxSphereBounds Bounds = Helmet->GetStaticMesh()->GetBounds();   //helmet space
			const float Size = static_cast<float>(Bounds.BoxExtent.GetMax());
			PlaceSpot(*Character, HeadSpot, *Helmet, NAME_None, Bounds.Origin, Size * HeadRadiusFactor, Size);
		}
	};

	if (ActorCache)
	{
		for (const TWeakObjectPtr<AFGCharacterPlayer>& Weak : ActorCache->GetPlayers())
		{
			ProcessPlayer(Weak.Get());
		}
	}
	else
	{
		ForEachObjectOfClass(AFGCharacterPlayer::StaticClass(), [&ProcessPlayer](UObject* Object)
		{
			ProcessPlayer(Cast<AFGCharacterPlayer>(Object));
		}, true);
	}
}

//add stencil mark
bool FWinterSnowDecal::MarkMesh(TMap<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark>& Marks, UPrimitiveComponent& Mesh, const int32 Wanted)
{
	const bool bDrawn = Mesh.bRenderCustomDepth;
	const int32 Value = Mesh.CustomDepthStencilValue;
	int32 Given = BodyMark;
	if (Wanted == BodyMark)
	{
		if (bDrawn && Value != BodyMark)
		{
			return false;
		}
		if (bDrawn)
		{
			return true;
		}
	}
	else
	{
		if (Value & 64)
		{
			return false;
		}
		Given = Value | Wanted;
		if (bDrawn && Value == Given)
		{
			return true;
		}
	}
	FMeshMark* Mark = Marks.Find(&Mesh);
	if (!Mark)
	{
		Mark = &Marks.Add(&Mesh);
		Mark->bDrawn = bDrawn;
		Mark->Stencil = Value;
	}
	Mark->Given = Given;
	Mesh.SetCustomDepthStencilValue(Given);
	Mesh.SetRenderCustomDepth(true);
	return true;
}

//snow decal on a body part
void FWinterSnowDecal::PlaceSpot(AActor& Character, const int32 Spot, USceneComponent& Parent, const FName Socket, const FVector& Offset, const float Radius, const float HalfDepth)
{
	FPlayerSnow& Snow = PlayerSnow.FindOrAdd(&Character);
	const FVector Size(HalfDepth, Radius, Radius);
	if (UDecalComponent* Existing = Snow.Decals[Spot].Get())
	{
		if (!Existing->GetRelativeLocation().Equals(Offset, 0.1) || !Existing->DecalSize.Equals(Size, 0.1))
		{
			Existing->SetRelativeLocation(Offset);
			Existing->DecalSize = Size;
			Existing->MarkRenderStateDirty();
		}
		return;
	}
	UDecalComponent* Decal = NewObject<UDecalComponent>(&Character, NAME_None, RF_Transient);
	Decal->SetUsingAbsoluteRotation(true);
	Decal->SetUsingAbsoluteScale(true);
	Decal->SetupAttachment(&Parent, Socket);
	Decal->SetRelativeLocation(Offset);
	Decal->SetRelativeRotation(FRotator(-90.0, 0.0, 0.0));
	Decal->DecalSize = Size;
	Decal->SetFadeScreenSize(0.0f);
	Decal->SortOrder = 1;
	Decal->SetDecalMaterial(PlayerInstance.Get());
	Decal->RegisterComponent();
	Snow.Decals[Spot] = Decal;
}

//return to default
void FWinterSnowDecal::RestorePlayers()
{
	for (TPair<TWeakObjectPtr<AActor>, FPlayerSnow>& Pair : PlayerSnow)
	{
		RemovePlayerSnow(Pair.Value);
	}
	PlayerSnow.Reset();
	RestoreMarks(PlayerMarks);
	RestoreDecalFlags(ChangedPlayers);
}

void FWinterSnowDecal::RestoreMarks(TMap<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark>& Marks)
{
	for (const TPair<TWeakObjectPtr<UPrimitiveComponent>, FMeshMark>& Pair : Marks)
	{
		UPrimitiveComponent* Mesh = Pair.Key.Get();
		if (Mesh && Mesh->CustomDepthStencilValue == Pair.Value.Given)
		{
			Mesh->SetCustomDepthStencilValue(Pair.Value.Stencil);
			Mesh->SetRenderCustomDepth(Pair.Value.bDrawn);
		}
	}
	Marks.Reset();
}

void FWinterSnowDecal::RemovePlayerSnow(FPlayerSnow& Snow)
{
	for (TWeakObjectPtr<UDecalComponent>& Weak : Snow.Decals)
	{
		if (UDecalComponent* Decal = Weak.Get())
		{
			Decal->DestroyComponent();
		}
		Weak.Reset();
	}
}

//player material
void FWinterSnowDecal::MakeGlassMaterial(const FWinterSettings& Settings)
{
	UWorld* World = WorldPtr.Get();
	if (!World || !Settings.bGlassSnow)
	{
		GlassInstance.Reset();
		return;
	}
	if (GlassInstance.IsValid())
	{
		return;
	}
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, WinterGame::ModGlassSnowMaterial, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Base)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("Glass snow: the material '%s' could not be loaded"), WinterGame::ModGlassSnowMaterial);
		return;
	}
	GlassInstance.Reset(UMaterialInstanceDynamic::Create(Base, World));
	bTexturesSet = false;
	bRealSnowSet = false;
}

void FWinterSnowDecal::MakePlayerMaterial(const FWinterSettings& Settings)
{
	UWorld* World = WorldPtr.Get();
	FWinterSettings Plain = Settings;
	Plain.bFlatSnow = false;
	if (!World || (PlayerInstance.IsValid() && InstanceNameFor(Plain) == PlayerName))
	{
		return;
	}
	FString Name;
	UMaterialInstanceDynamic* Material = MakeMaterial(*World, Plain, Name);
	if (!Material)
	{
		return;
	}
	Material->SetScalarParameterValue(PlayerPassParameter, 1.0f);
	PlayerInstance.Reset(Material);
	PlayerName = Name;
	bTexturesSet = false;
	bRealSnowSet = false;
	for (TPair<TWeakObjectPtr<AActor>, FPlayerSnow>& Pair : PlayerSnow)
	{
		for (const TWeakObjectPtr<UDecalComponent>& Weak : Pair.Value.Decals)
		{
			if (UDecalComponent* Decal = Weak.Get())
			{
				Decal->SetDecalMaterial(Material);
			}
		}
	}
}

//snow on creatures
void FWinterSnowDecal::ScanCreatures(UWorld& World)
{
	ForgetGoneMeshes(ChangedCreatures);
	for (auto It = CreatureMarks.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	const auto ProcessCreature = [this, &World](AFGCreature* Creature)
	{
		if (!Creature || !IsValid(Creature) || Creature->GetWorld() != &World)
		{
			return;
		}
		GiveMeshesTheFlag(*Creature, ChangedCreatures);

		//marks are only needed for flat snow
		if (!bFlatSnow)
		{
			return;
		}
		TArray<AActor*> Actors;
		Actors.Add(Creature);
		Creature->GetAttachedActors(Actors, false, true);
		TInlineComponentArray<UMeshComponent*> Meshes;
		for (AActor* Owner : Actors)
		{
			Meshes.Reset();
			Owner->GetComponents<UMeshComponent>(Meshes);
			for (UMeshComponent* Mesh : Meshes)
			{
				if (IsValid(Mesh) && Mesh->IsRegistered() && Mesh->bReceivesDecals)
				{
					MarkMesh(CreatureMarks, *Mesh, CreatureMarkBit);
				}
			}
		}
	};

	if (ActorCache)
	{
		for (const TWeakObjectPtr<AFGCreature>& Weak : ActorCache->GetCreatures())
		{
			ProcessCreature(Weak.Get());
		}
	}
	else
	{
		ForEachObjectOfClass(AFGCreature::StaticClass(), [&ProcessCreature](UObject* Object)
		{
			ProcessCreature(Cast<AFGCreature>(Object));
		}, true);
	}
}

//return to default
void FWinterSnowDecal::RestoreCreatures()
{
	RestoreMarks(CreatureMarks);
	TakeTheFlagBack(ChangedCreatures);
}

//plain snow things, a few each frame
void FWinterSnowDecal::StartNaturalScan(UWorld& World, const FVector& CameraLocation)
{
	for (auto It = NaturalTags.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	PatchFoliageTypes();
	if (!HLODClass.IsValid())
	{
		HLODClass = FindObject<UClass>(nullptr, WinterGame::HLODActorClass);
	}
	if (!LandscapeActorClass.IsValid())
	{
		LandscapeActorClass = FindObject<UClass>(nullptr, WinterGame::LandscapeActorClass);
	}
	if (!LandscapeComponentClass.IsValid())
	{
		LandscapeComponentClass = FindObject<UClass>(nullptr, WinterGame::LandscapeComponentClass);
	}
	if (!EdibleClass.IsValid())
	{
		EdibleClass = FindObject<UClass>(nullptr, WinterGame::EdibleClass);
	}
	NaturalFrom = CameraLocation;
	NaturalFound.Reset();
	NaturalLevels.Reset();
	//destroyed leaves a gap, new go last
	const bool bAll = NaturalLooks++ % NaturalFullEvery == 0;
	const TMap<TWeakObjectPtr<const ULevel>, int32> Before = MoveTemp(NaturalDone);
	NaturalDone.Reset();
	for (const ULevel* Level : World.GetLevels())
	{
		if (!Level)
		{
			continue;
		}
		const int32 Now = Level->Actors.Num();
		const int32 Done = bAll ? 0 : Before.FindRef(Level);
		const int32 First = Done <= Now ? Done : 0;
		if (First < Now)
		{
			NaturalLevels.Add({ Level, First });
		}
		//level still loading
		if (Level->bIsVisible)
		{
			NaturalDone.Add(Level, Now);
		}
	}
}

void FWinterSnowDecal::StepNaturalScan()
{
	const double Begun = FPlatformTime::Seconds();
	while (!NaturalLevels.IsEmpty() && FPlatformTime::Seconds() - Begun < NaturalBudget)
	{
		//skip unloaded levels
		FNaturalLevel& At = NaturalLevels.Last();
		const ULevel* Level = At.Level.Get();
		if (!Level || At.Next >= Level->Actors.Num())
		{
			NaturalLevels.Pop(EAllowShrinking::No);
			continue;
		}
		AActor* Owner = Level->Actors[At.Next++];
		if (Owner && IsValid(Owner))
		{
			LookAtNatural(*Owner);
		}
	}
	if (NaturalLevels.IsEmpty())
	{
		FinishNaturalScan();
	}
}

EFlatKind FWinterSnowDecal::KindOfMesh(const UStaticMesh* Mesh)
{
	if (const EFlatKind* Known = MeshKinds.Find(Mesh))
	{
		return *Known;
	}
	const FString MeshPath = Mesh->GetPathName();
	const auto Has = [&MeshPath](std::initializer_list<const TCHAR*> Words)
	{
		return Algo::AnyOf(Words, [&MeshPath](const TCHAR* Word) { return MeshPath.Contains(Word, ESearchCase::IgnoreCase); });
	};
	//the game's names; leafy shrubs mostly have no "bush" in theirs
	const EFlatKind Kind = MeshPath.StartsWith(WinterGame::RockMeshFolder) || Has({ TEXT("Rock"), TEXT("Stalag"), TEXT("Stalact"), TEXT("Cave_Wall"), TEXT("Cave_Pillar"), TEXT("CaveFloor"), TEXT("CaveCeiling"), TEXT("Hotspring") }) ? EFlatKind::Rocks
		: Has({ TEXT("Tree"), TEXT("Trunk") }) ? EFlatKind::Trees
		: Has({ TEXT("Bush"), TEXT("Oleander"), TEXT("Ficus"), TEXT("Philodendron"), TEXT("Ceriman"), TEXT("Alocasia"), TEXT("BigLeaf"), TEXT("Fern") }) ? EFlatKind::Bushes
		: Has({ TEXT("Grass") }) ? EFlatKind::Grass
		: EFlatKind::Plants;
	MeshKinds.Add(Mesh, Kind);
	return Kind;
}

//what of one actor gets the plain snow
void FWinterSnowDecal::LookAtNatural(AActor& Owner)
{
	//any actor can carry foliage
	QueueFoliage(Owner);
	if (!bFlatSnow)
	{
		return;
	}

	const auto Want = [this](UPrimitiveComponent* Component)
	{
		if (Component && IsValid(Component) && Component->IsRegistered() && !NaturalTags.Contains(Component))
		{
			NaturalFound.Add({ Component, Component->Bounds.ComputeSquaredDistanceFromBoxToPoint(NaturalFrom) });
		}
	};
	const auto WantFoliage = [&](UFoliageInstancedStaticMeshComponent* Component)
	{
		const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
		if (Mesh && Component->bReceivesDecals && !KeepsFlat(KindOfMesh(Mesh)))
		{
			Want(Component);
		}
	};
	//foliage kept flat
	const auto WantMeshes = [&](const bool bAll)
	{
		TInlineComponentArray<UMeshComponent*> Meshes;
		Owner.GetComponents(Meshes);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (bAll && Mesh && Mesh->bReceivesDecals)
			{
				Want(Mesh);
			}
			else
			{
				WantFoliage(Cast<UFoliageInstancedStaticMeshComponent>(Mesh));
			}
		}
	};

	const UClass* Class = Owner.GetClass();

	//landscape stand-ins
	if (HLODClass.IsValid() && Class->IsChildOf(HLODClass.Get()))
	{
		if (!KeepsFlat(EFlatKind::Terrain) && Owner.GetName().Contains(TEXT("Landscape")))
		{
			WantMeshes(true);
		}
		return;
	}

	//cliffs
	if (const AFGCliffActor* Cliff = Cast<AFGCliffActor>(&Owner))
	{
		if (!KeepsFlat(EFlatKind::Cliffs))
		{
			Want(Cliff->GetMeshComponent());
		}
		return;
	}

	if (Class->IsChildOf(AInstancedFoliageActor::StaticClass()))
	{
		TInlineComponentArray<UFoliageInstancedStaticMeshComponent*> Foliage;
		Owner.GetComponents(Foliage);
		for (UFoliageInstancedStaticMeshComponent* Component : Foliage)
		{
			WantFoliage(Component);
		}
		return;
	}

	//landscape, and the grass it grows
	if (LandscapeActorClass.IsValid() && LandscapeComponentClass.IsValid() && Class->IsChildOf(LandscapeActorClass.Get()))
	{
		TInlineComponentArray<UPrimitiveComponent*> Parts;
		Owner.GetComponents(Parts);
		for (UPrimitiveComponent* Part : Parts)
		{
			if (!Part)
			{
				continue;
			}
			EFlatKind Kind = EFlatKind::Terrain;
			if (const UInstancedStaticMeshComponent* Grown = Cast<UInstancedStaticMeshComponent>(Part))
			{
				const UStaticMesh* Mesh = Grown->GetStaticMesh();
				if (!Mesh || !Grown->bReceivesDecals)
				{
					continue;
				}
				//small things the ground grows count as grass
				Kind = KindOfMesh(Mesh);
				Kind = Kind == EFlatKind::Plants ? EFlatKind::Grass : Kind;
			}
			else if (!Part->IsA(LandscapeComponentClass.Get()) && !(Part->IsA<UMeshComponent>() && Part->bReceivesDecals))
			{
				continue;
			}
			if (!KeepsFlat(Kind))
			{
				Want(Part);
			}
		}
		return;
	}

	//props, nodes, rocks
	const bool* Known = PlainClasses.Find(Class);
	bool bCandidate = Known && *Known;
	if (!Known)
	{
		bCandidate = FWinterMarkRules::GetGroup(Class) == EWinterGroup::None
			&& !Class->IsChildOf(ACharacter::StaticClass())                  //have own marks
			&& !Class->IsChildOf(AAbstractInstanceManager::StaticClass())    //lightweight buildables
			&& !Class->IsChildOf(ADecalActor::StaticClass());
		PlainClasses.Add(Class, bCandidate);
	}
	if (!bCandidate)
	{
		return;
	}
	EFlatKind Kind = EFlatKind::Other;
	if (Owner.IsA<AFGResourceNodeBase>())
	{
		Kind = EFlatKind::ResourceNodes;
	}
	else if (EdibleClass.IsValid() && Owner.IsA(EdibleClass.Get()))
	{
		//berry and nut bushes are bushes
		Kind = Class->GetName().Contains(TEXT("Bush")) ? EFlatKind::Bushes : EFlatKind::Plants;
	}
	else if (const AStaticMeshActor* Single = Cast<AStaticMeshActor>(&Owner))
	{
		const UStaticMeshComponent* Component = Single->GetStaticMeshComponent();
		const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
		if (Mesh)
		{
			//a placed plant is a plant, any other placed thing is "other"
			const EFlatKind Found = KindOfMesh(Mesh);
			if (Found != EFlatKind::Plants || Mesh->GetPathName().Contains(TEXT("/Foliage/")))
			{
				Kind = Found;
			}
		}
	}
	WantMeshes(!KeepsFlat(Kind));
}

void FWinterSnowDecal::FinishNaturalScan()
{
	//keep untagged ones
	for (const TWeakObjectPtr<UPrimitiveComponent>& Weak : PendingNatural)
	{
		if (const UPrimitiveComponent* Component = Weak.Get())
		{
			NaturalFound.Add({ Weak, Component->Bounds.ComputeSquaredDistanceFromBoxToPoint(NaturalFrom) });
		}
	}

	//nearest last, it is taken first
	NaturalFound.Sort([](const FNaturalFound& A, const FNaturalFound& B) { return A.DistanceSquared > B.DistanceSquared; });
	PendingNatural.Reset();
	TSet<TWeakObjectPtr<UPrimitiveComponent>> Taken;
	for (const FNaturalFound& Item : NaturalFound)
	{
		//each only once
		bool bTaken = false;
		Taken.Add(Item.Component, &bTaken);
		if (!bTaken && !NaturalTags.Contains(Item.Component))
		{
			PendingNatural.Add(Item.Component);
		}
	}
	NaturalFound.Reset();

	SortFoliage(NaturalFrom);

	//back off when idle
	NaturalIdleScans = PendingNatural.IsEmpty() && PendingFoliage.IsEmpty() ? NaturalIdleScans + 1 : 0;
	NextNaturalScan = FPlatformTime::Seconds() + NaturalScanSeconds * double(1 << FMath::Min(NaturalIdleScans / 6, 2));
}

//bit per kind
uint32 FWinterSnowDecal::FlatMaskOf(const FWinterSettings& Settings)
{
	const bool Flags[] = { Settings.bFlatTerrain, Settings.bFlatCliffs, Settings.bFlatRocks, Settings.bFlatTrees, Settings.bFlatBushes,
		Settings.bFlatGrass, Settings.bFlatPlants, Settings.bFlatResourceNodes, Settings.bFlatOther };
	uint32 Mask = 0;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Flags); ++Index)
	{
		Mask |= Flags[Index] ? (1u << Index) : 0u;
	}
	return Mask;
}

//return to default
void FWinterSnowDecal::RestoreNatural()
{
	PendingNatural.Reset();
	NaturalLevels.Reset();
	NaturalFound.Reset();
	NaturalDone.Reset();
	NaturalLooks = 0;
	NextNaturalScan = 0.0;
	for (const TPair<TWeakObjectPtr<UPrimitiveComponent>, bool>& Pair : NaturalTags)
	{
		if (UPrimitiveComponent* Component = Pair.Key.Get())
		{
			Component->SetCastContactShadow(Pair.Value);
		}
	}
	NaturalTags.Reset();
	RestoreContactShadows();
}

//plain snow tag
void FWinterSnowDecal::TagNatural(TMap<TWeakObjectPtr<UPrimitiveComponent>, bool>& Tags, UPrimitiveComponent& Component)
{
	if (!Tags.Contains(&Component))
	{
		Tags.Add(&Component, Component.bCastContactShadow);
		Component.SetCastContactShadow(false);
	}
}

//same shading for both
void FWinterSnowDecal::EvenContactShadows(UWorld& World)
{
	ForEachObjectOfClass(UDirectionalLightComponent::StaticClass(), [this, &World](UObject* Object)
	{
		UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(Object);
		if (!Sun || !IsValid(Sun) || Sun->GetWorld() != &World || Sun->ContactShadowNonCastingIntensity == Sun->ContactShadowCastingIntensity)
		{
			return;
		}
		if (!Suns.Contains(Sun))
		{
			Suns.Add(Sun, Sun->ContactShadowNonCastingIntensity);
		}
		Sun->ContactShadowNonCastingIntensity = Sun->ContactShadowCastingIntensity;
		Sun->MarkRenderStateDirty();
	}, true);
}

void FWinterSnowDecal::RestoreContactShadows()
{
	for (const TPair<TWeakObjectPtr<ULightComponent>, float>& Pair : Suns)
	{
		if (ULightComponent* Sun = Pair.Key.Get())
		{
			Sun->ContactShadowNonCastingIntensity = Pair.Value;
			Sun->MarkRenderStateDirty();
		}
	}
	Suns.Reset();
	NextSunCheck = 0.0;
}

//only the flat snow reads it
void FWinterSnowDecal::UpdateSurfaceCopy()
{
	if (bFlatSnow)
	{
		SurfaceCopy.Start();
	}
	else
	{
		SurfaceCopy.Stop();
		bTexturesSet = false;
	}
}

//warm machines
namespace
{
	constexpr int32 HeatCells = 512;
	constexpr float HeatCellCm = 100.0f;
	constexpr int32 HeatSnapCells = 16;
	constexpr int32 HeatMarginCells = 64;
	//time to start warming
	constexpr float HeatRiseSeconds = 30.0f;
	//time to cool ground
	constexpr float HeatFadeSeconds = 60.0f;
	constexpr float ManufacturerMarginCm = 300.0f;
	constexpr float GeneratorMarginCm = 500.0f;
	constexpr float HeatStrength = 0.95f;

	constexpr double TickSeconds = 0.1;
	constexpr double UploadSeconds = 0.2;
	constexpr double ScanSeconds = 2.0;
	constexpr double HeatSeconds = 1.0;
	//time per tick for looking at machines
	constexpr double MachineBudget = 0.0003;

}

//make map
bool FWinterGroundMap::FGrid::Make(const int32 InSize, const float InCellCm)
{
	UTexture2D* NewTexture = UTexture2D::CreateTransient(InSize, InSize, PF_G8);
	if (!NewTexture)
	{
		return false;
	}
	NewTexture->SRGB = false;
	NewTexture->Filter = TF_Bilinear;
	NewTexture->AddressX = TA_Clamp;
	NewTexture->AddressY = TA_Clamp;
	NewTexture->NeverStream = true;
	NewTexture->UpdateResource();

	Size = InSize;
	CellCm = InCellCm;
	Cells.Init(0.0f, Size * Size);
	Texture.Reset(NewTexture);
	Origin = FIntPoint::ZeroValue;
	bPlaced = false;
	bUploaded = false;
	bDirty = true;
	return true;
}

void FWinterGroundMap::FGrid::Unmake()
{
	Size = 0;
	CellCm = 0.0f;
	Cells.Empty();
	Texture.Reset();
	bPlaced = false;
	bUploaded = false;
	bDirty = false;
}

//move map with camera
bool FWinterGroundMap::FGrid::Recenter(const FVector2D& CenterCm, const int32 SnapCells, const int32 MarginCells)
{
	const FIntPoint CenterCell(FMath::FloorToInt(CenterCm.X / CellCm), FMath::FloorToInt(CenterCm.Y / CellCm));
	const FIntPoint Middle = Origin + FIntPoint(Size / 2, Size / 2);
	if (bPlaced && FMath::Abs(CenterCell.X - Middle.X) <= MarginCells && FMath::Abs(CenterCell.Y - Middle.Y) <= MarginCells)
	{
		return false;
	}

	const auto Snap = [SnapCells](const int32 Value) { return FMath::FloorToInt(float(Value) / float(SnapCells)) * SnapCells; };
	const FIntPoint NewOrigin(Snap(CenterCell.X - Size / 2), Snap(CenterCell.Y - Size / 2));
	if (bPlaced && NewOrigin == Origin)
	{
		return false;
	}

	FMemory::Memzero(Cells.GetData(), sizeof(float) * Cells.Num());

	Origin = NewOrigin;
	bPlaced = true;
	bDirty = true;
	return true;
}

//cells to texture
void FWinterGroundMap::FGrid::Upload()
{
	UTexture2D* Target = Texture.Get();
	if (!Target || !Target->GetResource() || Cells.IsEmpty())
	{
		return;
	}

	const int32 Count = Cells.Num();
	uint8* Bytes = static_cast<uint8*>(FMemory::Malloc(Count));
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Bytes[Index] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Cells[Index] * 255.0f), 0, 255));
	}

	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Size, Size);
	Target->UpdateTextureRegions(0, 1, Region, Size, 1, Bytes, [](uint8* Data, const FUpdateTextureRegion2D* Regions)
	{
		FMemory::Free(Data);
		delete Regions;
	});

	UploadedOrigin = Origin;
	bUploaded = true;
	bDirty = false;
}

FWinterGroundMap::~FWinterGroundMap()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
}

//start / apply settings
void FWinterGroundMap::Start(UWorld& World, const FWinterSettings& Settings)
{
	if (!Settings.bWarmMachines)
	{
		Stop();
		return;
	}

	WorldPtr = &World;

	if (!Heat.IsMade())
	{
		if (!Heat.Make(HeatCells, HeatCellCm))
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("Ground map: the warmth texture could not be made, no melting"));
		}
		Machines.Reset();
		ForgetMachines();
		bHeatSettled = false;
		NextScan = 0.0;
		LastHeat = FPlatformTime::Seconds();
	}

	bWarmMachines = Heat.IsMade();

	bRunning = true;
	if (bWarmMachines && !TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterGroundMap::Tick), static_cast<float>(TickSeconds));
	}
	PushParameters(true);
}

//stop
void FWinterGroundMap::Stop()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	Heat.Unmake();
	bWarmMachines = false;
	bHeatActive = false;
	PushParameters(true);

	Machines.Reset();
	ForgetMachines();
	WorldPtr.Reset();
	Collection.Reset();
	bRunning = false;
	bHeatSettled = false;
}

UTexture* FWinterGroundMap::GetHeatTexture() const
{
	return Heat.Texture.Get();
}

//periodic update
bool FWinterGroundMap::Tick(float /*DeltaTime*/)
{
	UWorld* World = WorldPtr.Get();
	if (!bRunning || !World)
	{
		return true;
	}

	const APlayerController* Controller = GEngine ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (!Camera)
	{
		return true;
	}
	const FVector CameraLocation = Camera->GetCameraLocation();
	const FVector2D CameraCm(CameraLocation.X, CameraLocation.Y);
	const double Now = FPlatformTime::Seconds();

	if (bWarmMachines)
	{
		if (!bScanning && Now >= NextScan)
		{
			NextScan = Now + ScanSeconds;
			StartMachineScan(CameraCm);
		}
		if (bScanning)
		{
			StepMachineScan(*World);
		}
		if (Now >= NextHeat)
		{
			NextHeat = Now + HeatSeconds;
			UpdateHeat(static_cast<float>(Now - LastHeat), CameraCm);
			LastHeat = Now;
		}
	}

	if (Now >= NextUpload && Heat.bDirty)
	{
		NextUpload = Now + UploadSeconds;
		Heat.Upload();
		PushParameters(false);
	}
	return true;
}

//map position to material
void FWinterGroundMap::PushParameters(const bool bForce)
{
	UWorld* World = WorldPtr.Get();
	if (!World)
	{
		return;
	}

	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, WinterGame::ModCollection, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("Material parameter collection '%s' could not be loaded: the ground maps have no effect"), WinterGame::ModCollection);
			return;
		}
		Collection = Asset;
	}
	UMaterialParameterCollectionInstance* Instance = World->GetParameterCollectionInstance(Asset);
	if (!Instance)
	{
		return;
	}

	const auto Info = [](const FGrid& Grid, const float Strength, const bool bActive)
	{
		if (!Grid.IsMade() || !Grid.bUploaded || !bActive)
		{
			return FLinearColor(0.0f, 0.0f, 1.0f, 0.0f);
		}
		return FLinearColor(Grid.UploadedOrigin.X * Grid.CellCm, Grid.UploadedOrigin.Y * Grid.CellCm, Grid.SizeCm(), Strength);
	};
	const auto Write = [Instance](const TCHAR* Prefix, const FLinearColor& Value)
	{
		Instance->SetScalarParameterValue(FName(*FString::Printf(TEXT("Ground%sX"), Prefix)), Value.R);
		Instance->SetScalarParameterValue(FName(*FString::Printf(TEXT("Ground%sY"), Prefix)), Value.G);
		Instance->SetScalarParameterValue(FName(*FString::Printf(TEXT("Ground%sSize"), Prefix)), Value.B);
		Instance->SetScalarParameterValue(FName(*FString::Printf(TEXT("Ground%sStrength"), Prefix)), Value.A);
	};
	const FLinearColor NewHeat = Info(Heat, HeatStrength, bHeatActive);
	if (bForce || NewHeat != PushedHeat)
	{
		Write(TEXT("Heat"), NewHeat);
		PushedHeat = NewHeat;
	}
}

//only the pointers at once, the looking is spread
void FWinterGroundMap::StartMachineScan(const FVector2D& CameraCm)
{
	ForgetMachines();
	ScanFrom = CameraCm;
	bScanning = true;
	Known.Reserve(Machines.Num());
	for (int32 Index = 0; Index < Machines.Num(); ++Index)
	{
		if (const AFGBuildableFactory* Actor = Machines[Index].Actor.Get())
		{
			Known.Add(Actor, Index);
		}
	}
	if (ActorCache)
	{
		const TArray<TWeakObjectPtr<AFGBuildableFactory>>& CachedFactories = ActorCache->GetFactories();
		Unlooked.Reserve(CachedFactories.Num());
		for (const TWeakObjectPtr<AFGBuildableFactory>& Weak : CachedFactories)
		{
			if (AFGBuildableFactory* Factory = Weak.Get())
			{
				Unlooked.Add(Factory);
			}
		}
	}
	else
	{
		ForEachObjectOfClass(AFGBuildableFactory::StaticClass(), [this](UObject* Object)
		{
			Unlooked.Add(static_cast<AFGBuildableFactory*>(Object));
		}, true);
	}
}

void FWinterGroundMap::StepMachineScan(UWorld& World)
{
	const float Reach = Heat.SizeCm() * 0.5f + GeneratorMarginCm + 2000.0f;
	const double Begun = FPlatformTime::Seconds();

	while (!Unlooked.IsEmpty() && FPlatformTime::Seconds() - Begun < MachineBudget)
	{
		AFGBuildableFactory* Factory = Unlooked.Pop(EAllowShrinking::No).Get();
		if (!Factory || !IsValid(Factory) || Factory->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Factory->GetWorld() != &World)
		{
			continue;
		}
		const bool bGenerator = Factory->IsA<AFGBuildableGenerator>();
		if (!bGenerator && !Factory->IsA<AFGBuildableManufacturer>())
		{
			continue;
		}
		const FVector Location = Factory->GetActorLocation();
		if (FMath::Abs(Location.X - ScanFrom.X) > Reach || FMath::Abs(Location.Y - ScanFrom.Y) > Reach)
		{
			continue;
		}

		const bool bProducing = Factory->IsProducing();
		const int32* Old = Known.Find(Factory);

		//keep only working or still warm
		if (!bProducing && (!Old || Machines[*Old].Heat < 0.005f))
		{
			continue;
		}

		FFound Entry;
		if (Old)
		{
			Entry.Machine = Machines[*Old];
			Entry.Old = *Old;
		}
		else
		{
			FVector Origin;
			FVector Extent;
			Factory->GetActorBounds(/*bOnlyCollidingComponents=*/true, Origin, Extent);
			Entry.Machine.Actor = Factory;
			Entry.Machine.Center = FVector2D(Origin.X, Origin.Y);
			Entry.Machine.Extent = FVector2D(Extent.X, Extent.Y);
			Entry.Machine.MarginCm = bGenerator ? GeneratorMarginCm : ManufacturerMarginCm;
		}
		//redraw only on change
		bSameMachines &= Old && Entry.Machine.bProducing == bProducing;
		Entry.Machine.bProducing = bProducing;
		Found.Add(Entry);
	}
	if (!Unlooked.IsEmpty())
	{
		return;
	}

	TArray<FMachine> Fresh;
	Fresh.Reserve(Found.Num());
	for (FFound& Entry : Found)
	{
		//warmth moved on while looking
		if (Machines.IsValidIndex(Entry.Old))
		{
			Entry.Machine.Heat = Machines[Entry.Old].Heat;
		}
		Fresh.Add(Entry.Machine);
	}
	bHeatSettled &= bSameMachines && Fresh.Num() == Machines.Num();
	Machines = MoveTemp(Fresh);
	ForgetMachines();
}

void FWinterGroundMap::ForgetMachines()
{
	Unlooked.Reset();
	Found.Reset();
	Known.Reset();
	bScanning = false;
	bSameMachines = true;
}

//warm + cool ground
void FWinterGroundMap::UpdateHeat(const float Seconds, const FVector2D& CameraCm)
{
	const bool bMoved = Heat.Recenter(CameraCm, HeatSnapCells, HeatMarginCells);
	if (!bMoved && bHeatSettled)
	{
		return;
	}

	bool bSettled = true;
	for (FMachine& Machine : Machines)
	{
		const float Target = Machine.bProducing ? 1.0f : 0.0f;
		if (FMath::IsNearlyEqual(Machine.Heat, Target, 0.001f))
		{
			Machine.Heat = Target;
			continue;
		}
		bSettled = false;
		const float Rate = Seconds / (Target > Machine.Heat ? HeatRiseSeconds : HeatFadeSeconds);
		Machine.Heat = Target > Machine.Heat ? FMath::Min(Target, Machine.Heat + Rate) : FMath::Max(Target, Machine.Heat - Rate);
	}
	bHeatSettled = bSettled;

	//redraw map
	FMemory::Memzero(Heat.Cells.GetData(), sizeof(float) * Heat.Cells.Num());
	bool bAny = false;
	for (const FMachine& Machine : Machines)
	{
		if (Machine.Heat < 0.005f)
		{
			continue;
		}
		bAny = true;

		const FVector2D Low = Machine.Center - Machine.Extent - FVector2D(Machine.MarginCm, Machine.MarginCm);
		const FVector2D High = Machine.Center + Machine.Extent + FVector2D(Machine.MarginCm, Machine.MarginCm);
		const int32 X0 = FMath::Max(0, FMath::FloorToInt(Low.X / Heat.CellCm) - Heat.Origin.X);
		const int32 X1 = FMath::Min(Heat.Size - 1, FMath::FloorToInt(High.X / Heat.CellCm) - Heat.Origin.X);
		const int32 Y0 = FMath::Max(0, FMath::FloorToInt(Low.Y / Heat.CellCm) - Heat.Origin.Y);
		const int32 Y1 = FMath::Min(Heat.Size - 1, FMath::FloorToInt(High.Y / Heat.CellCm) - Heat.Origin.Y);
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X)
			{
				const FVector2D Centre((Heat.Origin.X + X + 0.5f) * Heat.CellCm, (Heat.Origin.Y + Y + 0.5f) * Heat.CellCm);
				const FVector2D Outside = ((Centre - Machine.Center).GetAbs() - Machine.Extent).ComponentMax(FVector2D::ZeroVector);
				const float Warmth = Machine.Heat * (1.0f - FMath::SmoothStep(0.0f, Machine.MarginCm, static_cast<float>(Outside.Size())));
				float& Cell = Heat.Cells[Y * Heat.Size + X];
				if (Warmth > Cell)
				{
					Cell = Warmth;
				}
			}
		}
	}
	bHeatActive = bAny;
	Heat.bDirty = true;
}

//footprints
namespace
{
	constexpr int32 ImprintCells = 2048;
	constexpr int32 ImprintPictureCells[3] = { 512, 1024, ImprintCells };
	constexpr double ImprintPictureHoldSeconds = 2.0;
	constexpr int32 ImprintMaxPatches = 16;
	constexpr float ImprintCellCm = 3.0f;
	constexpr float ImprintSizeCm = ImprintCells * ImprintCellCm;
	constexpr float ImprintSnapCm = 64 * ImprintCellCm;
	constexpr float ImprintRecentreCm = 500.0f;

	constexpr float ImprintFarCellCm = 30.0f;
	constexpr float ImprintFarSizeCm = ImprintCells * ImprintFarCellCm;
	constexpr float ImprintFarSnapCm = 64 * ImprintFarCellCm;
	constexpr float ImprintFarRecentreCm = 5000.0f;
	constexpr double ImprintFarSeconds = 1.0;

	constexpr float ImprintBelowCm = 3000.0f;
	constexpr float ImprintDepthCm = 6000.0f;

	constexpr float ImprintHeightBias = 1000000.0f;

	constexpr double ImprintFindSeconds = 0.5;
	constexpr double ImprintSeconds = 0.045;
	constexpr double ImprintStillSeconds = 2.0;
	constexpr float ImprintLongestSweepCm = 400.0f;
	constexpr int32 ImprintSweeps = 4;
	constexpr float ImprintSlideHalfCm = 22.0f;
	constexpr float ImprintSlideStepCm = 6.0f;
	constexpr int32 ImprintSlideParts = 8;
	constexpr float ImprintSlideHopCm = 30.0f;
	constexpr int32 ImprintFeet = 8;
	constexpr float ImprintToeDownCm = 7.0f;
	constexpr float ImprintAnkleDownCm = 15.0f;
	constexpr float ImprintToeUpCm = 9.0f;
	constexpr double ImprintToeDragCmPerSec = 240.0;
	constexpr float ImprintToeSeenCm = 20.0f;
	constexpr float ImprintHeelCm = 10.0f;
	constexpr float ImprintToeTipCm = 14.0f;
	constexpr float ImprintSoleHalfCm = 11.0f;
	constexpr float ImprintMovedCm = 2.0f;
	constexpr double ImprintPushSeconds = 0.5;

	//parameter names made once
	template <int32 Count>
	struct TNumberedNames
	{
		FName Of[Count];
		explicit TNumberedNames(const TCHAR* Prefix)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Of[Index] = FName(*FString::Printf(TEXT("%s%d"), Prefix, Index));
			}
		}
		FName operator[](const int32 Index) const { return Of[Index]; }
	};

	//feet of a character
	FVector ImprintPoint(const AActor& Actor)
	{
		FVector Point = Actor.GetActorLocation();
		if (const ACharacter* Character = Cast<ACharacter>(&Actor))
		{
			if (const UCapsuleComponent* Capsule = Character->GetCapsuleComponent())
			{
				Point.Z -= Capsule->GetScaledCapsuleHalfHeight();
			}
		}
		return Point;
	}

	//floor height + slope
	bool ImprintFloor(const ACharacter& Character, const FVector& At, FVector2D& OutSlope, double& OutZ)
	{
		OutSlope = FVector2D::ZeroVector;
		OutZ = At.Z;
		const UCharacterMovementComponent* Movement = Character.GetCharacterMovement();
		if (!Movement || !Movement->CurrentFloor.bBlockingHit)
		{
			return false;
		}
		const FVector Normal = Movement->CurrentFloor.HitResult.ImpactNormal;
		if (Normal.Z <= 0.5)
		{
			return false;
		}
		OutSlope = FVector2D(-Normal.X / Normal.Z, -Normal.Y / Normal.Z);
		const FVector Contact = Movement->CurrentFloor.HitResult.ImpactPoint;
		OutZ = Contact.Z + OutSlope.X * (At.X - Contact.X) + OutSlope.Y * (At.Y - Contact.Y);
		return true;
	}

	struct FImprintPatch
	{
		int32 X0;
		int32 Y0;
		int32 X1;
		int32 Y1;
	};

	//draw only the changed patches
	void DrawPatches(UWorld& World, UTextureRenderTarget2D& Target, UMaterialInterface& Material, const TArray<FImprintPatch, TInlineAllocator<ImprintMaxPatches>>& Patches)
	{
		UCanvas* Canvas = nullptr;
		FVector2D Size = FVector2D::ZeroVector;
		FDrawToRenderTargetContext Context;
		UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(&World, &Target, Canvas, Size, Context);
		if (Canvas && Size.X > 0.0 && Size.Y > 0.0)
		{
			for (const FImprintPatch& Patch : Patches)
			{
				const FVector2D At(Patch.X0, Patch.Y0);
				const FVector2D Wide(Patch.X1 - Patch.X0, Patch.Y1 - Patch.Y0);
				Canvas->K2_DrawMaterial(&Material, At, Wide, At / Size, Wide / Size);
			}
		}
		UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(&World, Context);
	}

	//ask the game if a player slides
	bool IsSlidingPlayer(AFGCharacterPlayer& Character)
	{
		UFunction* Function = Character.FindFunction(FName(WinterGame::PlayerSlidingFunction));
		if (!Function || Function->ParmsSize != sizeof(bool))
		{
			return false;
		}
		bool bSliding = false;
		Character.ProcessEvent(Function, &bSliding);
		return bSliding;
	}
}

FWinterImprints::~FWinterImprints()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
}

//start / apply duration
void FWinterImprints::Start(UWorld& World, const FWinterSettings& Settings)
{
	Lifetime = FMath::Max(Settings.FootprintSeconds, 1.0f);
	if (bRunning)
	{
		return;
	}

	WorldPtr = &World;
	Epoch = FPlatformTime::Seconds() - 1.0;
	NextFind = LastStamp = NextPush = NextFar = 0.0;
	PictureHeld = 0;
	PictureHoldUntil = 0.0;
	bHasFarWindow = false;
	Front = 0;
	bStamped = false;
	bHasWindow = false;
	if (!EnsureResources(World))
	{
		Stop();
		return;
	}
	bRunning = true;
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterImprints::Tick), 0.0f);
}

//stop
void FWinterImprints::Stop()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	bStamped = false;
	if (UWorld* World = WorldPtr.Get())
	{
		PushParameters(*World, 0.0f);
		if (!World->bIsTearingDown)
		{
			RemoveStandIns();
		}
		if (AActor* Actor = CameraActor.Get())
		{
			if (IsValid(Actor) && !World->bIsTearingDown)
			{
				Actor->Destroy();
			}
		}
	}
	CameraActor.Reset();
	Capture.Reset();
	Collection.Reset();
	for (TStrongObjectPtr<UTextureRenderTarget2D>& Picture : Pictures)
	{
		Picture.Reset();
	}
	CopyMaterial.Reset();
	Maps[0].Reset();
	Maps[1].Reset();
	StampMaterial.Reset();
	FarMap.Reset();
	FarScratch.Reset();
	FarMaterial.Reset();
	bHasFarWindow = false;
	Movers.Empty();
	StandIns.Empty();
	WorldPtr.Reset();
	bRunning = false;
}

UTexture* FWinterImprints::GetTexture(const int32 Index) const
{
	return Maps[Index & 1].Get();
}

UTexture* FWinterImprints::GetFarTexture() const
{
	return FarMap.Get();
}

//maps + camera
bool FWinterImprints::EnsureResources(UWorld& World)
{
	const auto MakeTarget = [](TStrongObjectPtr<UTextureRenderTarget2D>& Target, const ETextureRenderTargetFormat Format, const int32 Cells = ImprintCells)
	{
		UTextureRenderTarget2D* NewTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
		if (!NewTarget)
		{
			return false;
		}
		NewTarget->RenderTargetFormat = Format;
		NewTarget->bForceLinearGamma = true;
		NewTarget->bAutoGenerateMips = false;
		NewTarget->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
		NewTarget->InitAutoFormat(Cells, Cells);
		NewTarget->UpdateResourceImmediate(true);
		Target.Reset(NewTarget);
		return true;
	};
	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, WinterGame::ModImprintStampMaterial, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Parent)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("Imprints: the material '%s' could not be loaded, there are no imprints"), WinterGame::ModImprintStampMaterial);
		return false;
	}
	StampMaterial.Reset(UMaterialInstanceDynamic::Create(Parent, &World));
	UMaterialInterface* CopyParent = LoadObject<UMaterialInterface>(nullptr, WinterGame::ModImprintCopyMaterial, nullptr, LOAD_NoWarn | LOAD_Quiet);
	CopyMaterial.Reset(CopyParent ? UMaterialInstanceDynamic::Create(CopyParent, &World) : nullptr);
	UMaterialInterface* FarParent = LoadObject<UMaterialInterface>(nullptr, WinterGame::ModImprintFarMaterial, nullptr, LOAD_NoWarn | LOAD_Quiet);
	FarMaterial.Reset(FarParent ? UMaterialInstanceDynamic::Create(FarParent, &World) : nullptr);
	if (!FarMaterial.IsValid() || !CopyMaterial.IsValid() || !MakeTarget(FarMap, RTF_RG32f) || !MakeTarget(FarScratch, RTF_RG32f))
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("Imprints: the far map could not be made, there are no imprints"));
		return false;
	}
	if (!StampMaterial.IsValid() || !MakeTarget(Pictures[0], RTF_R32f, ImprintPictureCells[0]) || !MakeTarget(Pictures[1], RTF_R32f, ImprintPictureCells[1]) || !MakeTarget(Pictures[2], RTF_R32f, ImprintPictureCells[2]) || !MakeTarget(Maps[0], RTF_RG32f) || !MakeTarget(Maps[1], RTF_RG32f))
	{
		return false;
	}
	StampMaterial->EnsureIsComplete();
	CopyMaterial->EnsureIsComplete();
	FarMaterial->EnsureIsComplete();

	//camera actor
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
	if (!Actor)
	{
		return false;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transient);
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	Actor->SetActorEnableCollision(false);
	Actor->SetActorTickEnabled(false);
	CameraActor = Actor;

	//depth capture, straight up
	USceneCaptureComponent2D* Component = NewObject<USceneCaptureComponent2D>(Actor, NAME_None, RF_Transient);
	Component->bCaptureEveryFrame = false;
	Component->bCaptureOnMovement = false;
	Component->bAlwaysPersistRenderingState = false;
	//don't resize game buffers
	Component->bExcludeFromSceneTextureExtents = true;
	Component->CaptureSource = SCS_SceneDepth;
	Component->CompositeMode = SCCM_Overwrite;
	Component->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Component->ProjectionType = ECameraProjectionMode::Orthographic;
	Component->OrthoWidth = ImprintSizeCm; 
	Component->bUseCustomProjectionMatrix = true;
	Component->CustomProjectionMatrix = FReversedZOrthoMatrix(ImprintSizeCm * 0.5f, ImprintSizeCm * 0.5f, 1.0f / ImprintDepthCm, 0.0f);
	Component->TextureTarget = Pictures[2].Get();

	//everything else off
	WinterSwitchOff(*Component, WinterCamera::DepthOff);
	//coarser LODs for the 256px imprint depth capture (avoids capturing 87k-tri LOD0 meshes)
	Component->LODDistanceFactor = 4.0f;
	Component->AttachToComponent(Root, FAttachmentTransformRules::KeepWorldTransform);
	Component->RegisterComponent();
	Capture = Component;
	return true;
}

//periodic update
bool FWinterImprints::Tick(float /*DeltaTime*/)
{
	UWorld* World = WorldPtr.Get();
	if (!bRunning || !World || !Capture.IsValid())
	{
		return true;
	}
	const APlayerController* Controller = GEngine ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (!Pawn)
	{
		return true;
	}
	const FVector Around = Pawn->GetActorLocation();
	const double Seconds = FPlatformTime::Seconds();
	const float Now = static_cast<float>(Seconds - Epoch);

	if (Seconds >= NextFind)
	{
		NextFind = Seconds + ImprintFindSeconds;
		FindMovers(*World, Around);
	}

	//sliding players, note path every frame
	for (FMover& Mover : Movers)
	{
		AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(Mover.Actor.Get());
		if (!Character)
		{
			continue;
		}
		Mover.bSliding = IsSlidingPlayer(*Character);
		if (!Mover.bSliding)
		{
			continue;
		}
		const FVector Point = ImprintPoint(*Character);
		if (!Mover.SlidePoints.IsEmpty() && FVector::Dist(Point, Mover.SlidePoints.Last()) >= ImprintLongestSweepCm)
		{
			Mover.SlidePoints.Reset();
			Mover.SlideSlopes.Reset();
		}
		if (Mover.SlidePoints.IsEmpty() || FVector::Dist2D(Point, Mover.SlidePoints.Last()) >= ImprintSlideStepCm)
		{
			FVector2D Slope;
			double FloorZ = Point.Z;
			if (!ImprintFloor(*Character, Point, Slope, FloorZ) && !Mover.SlideSlopes.IsEmpty())
			{
				const FVector Last = Mover.SlidePoints.Last();
				const FVector2D Rise = Mover.SlideSlopes.Last();
				const double GoesOn = Last.Z + Rise.X * (Point.X - Last.X) + Rise.Y * (Point.Y - Last.Y);
				if (FMath::Abs(Point.Z - GoesOn) < ImprintSlideHopCm)
				{
					Slope = Rise;
					FloorZ = GoesOn;
				}
			}
			Mover.SlidePoints.Add(FVector(Point.X, Point.Y, FloorZ));
			Mover.SlideSlopes.Add(Slope);
		}
	}

	//did anything move
	bool bMoved = false;
	for (const FMover& Mover : Movers)
	{
		const AActor* Actor = Mover.Actor.Get();
		bMoved |= Actor && (FVector::DistSquared(ImprintPoint(*Actor), Mover.Seen) > ImprintMovedCm * ImprintMovedCm
			|| (Actor->IsA<AFGVehicle>() && FMath::Abs(FMath::FindDeltaAngleDegrees(Mover.SeenYaw, static_cast<float>(Actor->GetActorRotation().Yaw))) > 1.0f));
	}

	//take picture
	if (!Movers.IsEmpty() && Seconds - LastStamp >= (bMoved ? ImprintSeconds : ImprintStillSeconds)
		&& WinterTakeFrame(EWinterWork::Footprints, WinterShare::Picture))
	{
		LastStamp = Seconds;
		Stamp(*World, Around, Now);
		for (FMover& Mover : Movers)
		{
			if (const AActor* Actor = Mover.Actor.Get())
			{
				Mover.Seen = ImprintPoint(*Actor);
				Mover.SeenYaw = static_cast<float>(Actor->GetActorRotation().Yaw);
			}
		}
		NextPush = 0.0;
	}

	//far map
	//nothing new and still in place: the far map stays as it is
	if (bStamped && Seconds >= NextFar && (bFarStale || FarNeedsMove(Around)) && WinterTakeFrame(EWinterWork::Footprints, WinterShare::FarFootprints))
	{
		NextFar = Seconds + ImprintFarSeconds;
		bFarStale = false;
		UpdateFar(*World, Around, Now);
		NextPush = 0.0;
	}
	if (bStamped && Seconds >= NextPush)
	{
		NextPush = Seconds + ImprintPushSeconds;
		PushParameters(*World, Now);
	}
	return true;
}

//find movers around player
void FWinterImprints::FindMovers(UWorld& World, const FVector& Around)
{
	USceneCaptureComponent2D* Component = Capture.Get();
	if (!Component)
	{
		return;
	}

	for (auto It = StandIns.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	TMap<const AActor*, FMover> Known;
	for (const FMover& Mover : Movers)
	{
		if (const AActor* Actor = Mover.Actor.Get())
		{
			Known.Add(Actor, Mover);
		}
	}
	Movers.Reset();
	Component->ShowOnlyComponents.Reset();

	const float Reach = ImprintSizeCm * 0.5f + 500.0f;
	const auto Near = [&](const AActor* Actor)
	{
		if (!Actor || !IsValid(Actor) || Actor->GetWorld() != &World || Actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			return false;
		}
		const FVector Offset = Actor->GetActorLocation() - Around;
		return FMath::Abs(Offset.X) < Reach && FMath::Abs(Offset.Y) < Reach && FMath::Abs(Offset.Z) < ImprintBelowCm - 500.0f;
	};
	const auto Add = [&](AActor* Actor, UPrimitiveComponent* Mesh)
	{
		if (Mesh && Mesh->IsRegistered())
		{
			Component->ShowOnlyComponents.Add(Mesh);
			if (Movers.IsEmpty() || Movers.Last().Actor.Get() != Actor)
			{
				FMover Mover;
				Mover.Actor = Actor;
				if (const FMover* Before = Known.Find(Actor))
				{
					Mover = *Before;
				}
				Movers.Add(Mover);
			}
		}
	};

	const auto AddActorMeshes = [&](AActor* Actor)
	{
		if (!Near(Actor))
		{
			return;
		}
		TInlineComponentArray<UMeshComponent*> Meshes;
		Actor->GetComponents<UMeshComponent>(Meshes);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh && Mesh->IsVisible())
			{
				Add(Actor, Mesh);
			}
		}
	};

	const auto AddAll = [&](UClass* Class)
	{
		ForEachObjectOfClass(Class, [&](UObject* Object)
		{
			AddActorMeshes(Cast<AActor>(Object));
		}, true);
	};

	const auto ConsiderPlayer = [&](AFGCharacterPlayer* Character)
	{
		if (Near(Character))
		{
			if (USkeletalMeshComponent* Body = PlayerPart<USkeletalMeshComponent>(*Character, WinterGame::PlayerBodyProperty))
			{
				if (Body->IsVisible())
				{
					Add(Character, Body);
				}
				else if (USkeletalMeshComponent* Own = Character->GetMesh(); Own && Own->IsVisible())
				{
					Add(Character, EnsureStandIn(*Own));
				}
			}
		}
	};

	//players, first person needs the leg copy; creatures, vehicles, items
	if (ActorCache)
	{
		for (const TWeakObjectPtr<AFGCharacterPlayer>& Weak : ActorCache->GetPlayers())
		{
			ConsiderPlayer(Weak.Get());
		}
		for (const TWeakObjectPtr<AFGCreature>& Weak : ActorCache->GetCreatures())
		{
			AddActorMeshes(Weak.Get());
		}
		for (const TWeakObjectPtr<AFGVehicle>& Weak : ActorCache->GetVehicles())
		{
			AddActorMeshes(Weak.Get());
		}
		for (const TWeakObjectPtr<AFGItemPickup>& Weak : ActorCache->GetItemPickups())
		{
			AddActorMeshes(Weak.Get());
		}
	}
	else
	{
		ForEachObjectOfClass(AFGCharacterPlayer::StaticClass(), [&](UObject* Object)
		{
			ConsiderPlayer(Cast<AFGCharacterPlayer>(Object));
		}, true);
		AddAll(AFGCreature::StaticClass());
		AddAll(AFGVehicle::StaticClass());
		AddAll(AFGItemPickup::StaticClass());
	}
}

//copy that only the capture sees
USkeletalMeshComponent* FWinterImprints::EnsureStandIn(USkeletalMeshComponent& Source)
{
	TWeakObjectPtr<USkeletalMeshComponent>& Entry = StandIns.FindOrAdd(&Source);
	USkeletalMeshComponent* Copy = Entry.Get();
	const bool bNew = !Copy || !IsValid(Copy);
	if (bNew)
	{
		Copy = NewObject<USkeletalMeshComponent>(Source.GetOwner(), NAME_None, RF_Transient);
		Copy->bVisibleInSceneCaptureOnly = true;
		Copy->bReceivesDecals = false;
		Copy->CastShadow = false;
		Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Copy->SetupAttachment(&Source);
		Copy->RegisterComponent();
		Entry = Copy;
	}
	if (bNew || Copy->GetSkinnedAsset() != Source.GetSkinnedAsset())
	{
		Copy->SetSkinnedAssetAndUpdate(Source.GetSkinnedAsset());
		Copy->SetLeaderPoseComponent(&Source, /*bForceUpdate=*/true);
		for (int32 Index = 0; Index < Copy->GetNumMaterials(); ++Index)
		{
			Copy->SetMaterial(Index, UMaterial::GetDefaultMaterial(MD_Surface));
		}
	}
	if (!Copy->IsVisible())
	{
		Copy->SetVisibility(true);
	}
	return Copy;
}

//remove copies
void FWinterImprints::RemoveStandIns()
{
	for (const TPair<TWeakObjectPtr<USkeletalMeshComponent>, TWeakObjectPtr<USkeletalMeshComponent>>& Pair : StandIns)
	{
		USkeletalMeshComponent* Copy = Pair.Value.Get();
		if (Copy && IsValid(Copy))
		{
			Copy->DestroyComponent();
		}
	}
	StandIns.Empty();
}

//take picture and add to map
void FWinterImprints::Stamp(UWorld& World, const FVector& Around, const float Now)
{
	USceneCaptureComponent2D* Component = Capture.Get();
	UMaterialInstanceDynamic* Material = StampMaterial.Get();
	if (!Component || !Material || !Maps[0].IsValid() || !Maps[1].IsValid())
	{
		return;
	}

	//move window with player
	const FVector2D Player(Around.X, Around.Y);
	const FVector2D Middle = Corner + FVector2D(ImprintSizeCm * 0.5f, ImprintSizeCm * 0.5f);
	FVector2D NewCorner = Corner;
	if (!bHasWindow || FMath::Abs(Player.X - Middle.X) > ImprintRecentreCm || FMath::Abs(Player.Y - Middle.Y) > ImprintRecentreCm)
	{
		NewCorner.X = FMath::RoundToDouble((Player.X - ImprintSizeCm * 0.5f) / ImprintSnapCm) * ImprintSnapCm;
		NewCorner.Y = FMath::RoundToDouble((Player.Y - ImprintSizeCm * 0.5f) / ImprintSnapCm) * ImprintSnapCm;
	}
	const FVector2D Shift = bHasWindow ? NewCorner - Corner : FVector2D::ZeroVector;
	Corner = NewCorner;
	bHasWindow = true;

	//patches that can change
	TArray<FImprintPatch, TInlineAllocator<ImprintMaxPatches>> Patches;
	FImprintPatch All{ ImprintCells, ImprintCells, 0, 0 };
	for (const FMover& Mover : Movers)
	{
		const AActor* Actor = Mover.Actor.Get();
		if (!Actor)
		{
			continue;
		}
		const FVector At = ImprintPoint(*Actor);
		FBox2D Area(ForceInit);
		if (!Mover.bSliding)
		{
			double Reach = 100.0;
			for (const TWeakObjectPtr<UPrimitiveComponent>& Shown : Component->ShowOnlyComponents)
			{
				const UPrimitiveComponent* Mesh = Shown.Get();
				if (Mesh && Mesh->GetOwner() == Actor)
				{
					Reach = FMath::Max(Reach, FVector::Dist2D(Mesh->Bounds.Origin, At) + Mesh->Bounds.BoxExtent.Size2D());
				}
			}
			const FVector2D Half(Reach + 50.0, Reach + 50.0);
			Area += FVector2D(At) - Half;
			Area += FVector2D(At) + Half;
			if (FVector::Dist2D(At, Mover.Seen) < ImprintLongestSweepCm)
			{
				Area += FVector2D(Mover.Seen) - Half;
				Area += FVector2D(Mover.Seen) + Half;
			}
		}
		for (const FVector& Point : Mover.SlidePoints)
		{
			const FVector2D Half(ImprintSlideHalfCm + 10.0, ImprintSlideHalfCm + 10.0);
			Area += FVector2D(Point) - Half;
			Area += FVector2D(Point) + Half;
		}
		if (!Area.bIsValid)
		{
			continue;
		}
		FImprintPatch Patch;
		Patch.X0 = FMath::Clamp(FMath::FloorToInt32((Area.Min.Y - Corner.Y) / ImprintCellCm) - 2, 0, ImprintCells);
		Patch.X1 = FMath::Clamp(FMath::CeilToInt32((Area.Max.Y - Corner.Y) / ImprintCellCm) + 2, 0, ImprintCells);
		Patch.Y0 = FMath::Clamp(FMath::FloorToInt32((Area.Min.X - Corner.X) / ImprintCellCm) - 2, 0, ImprintCells);
		Patch.Y1 = FMath::Clamp(FMath::CeilToInt32((Area.Max.X - Corner.X) / ImprintCellCm) + 2, 0, ImprintCells);
		if (Patch.X1 <= Patch.X0 || Patch.Y1 <= Patch.Y0)
		{
			continue;
		}
		All = { FMath::Min(All.X0, Patch.X0), FMath::Min(All.Y0, Patch.Y0), FMath::Max(All.X1, Patch.X1), FMath::Max(All.Y1, Patch.Y1) };
		if (Patches.Num() < ImprintMaxPatches)
		{
			Patches.Add(Patch);
		}
		else
		{
			Patches.Reset();
			Patches.Add(All);
		}
	}
	if (Patches.Num() == 1)
	{
		Patches[0] = All;
	}
	const bool bWhole = !bStamped || !Shift.IsZero();
	if (Patches.IsEmpty() && !bWhole)
	{
		return;
	}

	//smallest picture that fits
	const int32 Wide = FMath::Max3(All.X1 - All.X0, All.Y1 - All.Y0, 0);
	int32 Which = Wide <= ImprintPictureCells[0] ? 0 : Wide <= ImprintPictureCells[1] ? 1 : 2;
	const double Seconds = FPlatformTime::Seconds();
	if (Which >= PictureHeld)
	{
		PictureHeld = Which;
		PictureHoldUntil = Seconds + ImprintPictureHoldSeconds;
	}
	else if (Seconds < PictureHoldUntil)
	{
		Which = PictureHeld;
	}
	else
	{
		PictureHeld = Which;
	}
	const int32 Cells = ImprintPictureCells[Which];
	const int32 FromX = FMath::Clamp((All.X0 + All.X1 - Cells) / 2, 0, ImprintCells - Cells);
	const int32 FromY = FMath::Clamp((All.Y0 + All.Y1 - Cells) / 2, 0, ImprintCells - Cells);
	const float PictureCm = Cells * ImprintCellCm;

	//aim camera
	const float CameraZ = static_cast<float>(Around.Z) - ImprintBelowCm;
	Component->TextureTarget = Pictures[Which].Get();
	Component->OrthoWidth = PictureCm;
	Component->CustomProjectionMatrix = FReversedZOrthoMatrix(PictureCm * 0.5f, PictureCm * 0.5f, 1.0f / ImprintDepthCm, 0.0f);
	Component->SetWorldLocationAndRotation(FVector(Corner.X + FromY * ImprintCellCm + PictureCm * 0.5f, Corner.Y + FromX * ImprintCellCm + PictureCm * 0.5f, CameraZ), FRotator(90.0, 0.0, 0.0));

	//picture without sliding players (skip ShowOnlyComponents copy unless a mover is sliding)
	bool bAnySliding = false;
	for (const FMover& Mover : Movers)
	{
		if (Mover.bSliding)
		{
			bAnySliding = true;
			break;
		}
	}
	if (bAnySliding)
	{
		const auto AllShown = Component->ShowOnlyComponents;
		for (const FMover& Mover : Movers)
		{
			if (Mover.bSliding)
			{
				const AActor* Slider = Mover.Actor.Get();
				Component->ShowOnlyComponents.RemoveAll([Slider](const TWeakObjectPtr<UPrimitiveComponent>& Shown) { return Shown.IsValid() && Shown->GetOwner() == Slider; });
			}
		}
		Component->CaptureScene();
		Component->ShowOnlyComponents = AllShown;
	}
	else
	{
		Component->CaptureScene();
	}

	//slide strokes
	static const TNumberedNames<ImprintSlideParts> SlideA(TEXT("SlideA")), SlideB(TEXT("SlideB")), SlideC(TEXT("SlideC"));
	int32 Part = 0;
	for (FMover& Mover : Movers)
	{
		const int32 Points = Mover.SlidePoints.Num();
		const int32 Segments = FMath::Min(Points - 1, ImprintSlideParts - Part);
		for (int32 Segment = 0; Segment < Segments; ++Segment, ++Part)
		{
			const int32 From = Segment * (Points - 1) / Segments;
			const int32 To = (Segment + 1) * (Points - 1) / Segments;
			const FVector A = Mover.SlidePoints[From];
			const FVector B = Mover.SlidePoints[To];
			const FVector2D Slope = Mover.SlideSlopes[To];
			Material->SetVectorParameterValue(SlideA[Part],
				FLinearColor(static_cast<float>((A.Y - Corner.Y) / ImprintSizeCm), static_cast<float>((A.X - Corner.X) / ImprintSizeCm), static_cast<float>(A.Z - CameraZ), 0.0f));
			Material->SetVectorParameterValue(SlideB[Part],
				FLinearColor(static_cast<float>((B.Y - Corner.Y) / ImprintSizeCm), static_cast<float>((B.X - Corner.X) / ImprintSizeCm), static_cast<float>(B.Z - CameraZ), 0.0f));
			Material->SetVectorParameterValue(SlideC[Part],
				FLinearColor(static_cast<float>(Slope.Y * ImprintSizeCm), static_cast<float>(Slope.X * ImprintSizeCm), ImprintSlideHalfCm / ImprintSizeCm, 0.0f));
		}
		if (!Mover.bSliding)
		{
			Mover.SlidePoints.Reset();
			Mover.SlideSlopes.Reset();
		}
		else if (Points > 1)
		{
			Mover.SlidePoints.RemoveAt(0, Points - 1);
			Mover.SlideSlopes.RemoveAt(0, Points - 1);
		}
	}
	for (; Part < ImprintSlideParts; ++Part)
	{
		Material->SetVectorParameterValue(SlideC[Part], FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
	}

	//vehicle tracks
	struct FSweep
	{
		FVector At;
		FVector Way;
		float Turn;
		float Radius;
	};
	TArray<FSweep, TInlineAllocator<8>> Sweeps;
	for (const FMover& Mover : Movers)
	{
		const AActor* Actor = Mover.Actor.Get();
		if (!Actor || !Actor->IsA<AFGVehicle>())
		{
			continue;
		}
		FSweep Sweep{ ImprintPoint(*Actor), FVector::ZeroVector, 0.0f, 0.0f };
		Sweep.Way = Sweep.At - Mover.Seen;
		if (Sweep.Way.Size2D() >= ImprintLongestSweepCm)
		{
			continue;
		}
		Sweep.Turn = FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(Mover.SeenYaw, static_cast<float>(Actor->GetActorRotation().Yaw)));
		for (const TWeakObjectPtr<UPrimitiveComponent>& Shown : Component->ShowOnlyComponents)
		{
			const UPrimitiveComponent* Mesh = Shown.Get();
			if (Mesh && Mesh->GetOwner() == Actor)
			{
				Sweep.Radius = FMath::Max(Sweep.Radius, static_cast<float>(FVector::Dist2D(Mesh->Bounds.Origin, Sweep.At) + Mesh->Bounds.BoxExtent.Size2D()));
			}
		}
		if (Sweep.Way.Size2D() + FMath::Abs(Sweep.Turn) * Sweep.Radius > ImprintMovedCm)
		{
			Sweeps.Add(Sweep);
		}
	}
	Sweeps.Sort([](const FSweep& A, const FSweep& B) { return A.Way.SizeSquared2D() > B.Way.SizeSquared2D(); });
	static const TNumberedNames<ImprintSweeps> AtName(TEXT("At")), ByName(TEXT("By")), UpName(TEXT("Up"));
	for (int32 Index = 0; Index < ImprintSweeps; ++Index)
	{
		FLinearColor At(0.0f, 0.0f, 0.0f, 0.0f);
		FLinearColor By(0.0f, 0.0f, 0.0f, 0.0f);
		FLinearColor Up(0.0f, 0.0f, 0.0f, 0.0f);
		if (Sweeps.IsValidIndex(Index))
		{
			const FSweep& Sweep = Sweeps[Index];
			At = FLinearColor(static_cast<float>((Sweep.At.Y - Corner.Y) / ImprintSizeCm), static_cast<float>((Sweep.At.X - Corner.X) / ImprintSizeCm), Sweep.Radius / ImprintSizeCm, 0.0f);
			By = FLinearColor(static_cast<float>(Sweep.Way.Y / ImprintSizeCm), static_cast<float>(Sweep.Way.X / ImprintSizeCm), Sweep.Turn, 0.0f);
			Up = FLinearColor(static_cast<float>(Sweep.Way.Z), 0.0f, 0.0f, 0.0f);
		}
		Material->SetVectorParameterValue(AtName[Index], At);
		Material->SetVectorParameterValue(ByName[Index], By);
		Material->SetVectorParameterValue(UpName[Index], Up);
	}

	//footsteps, nearest players first
	TArray<FMover*, TInlineAllocator<8>> Walkers;
	for (FMover& Mover : Movers)
	{
		AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(Mover.Actor.Get());
		if (Character && !Mover.bSliding)
		{
			Walkers.Add(&Mover);
		}
	}
	Walkers.Sort([&Around](const FMover& A, const FMover& B)
	{
		return FVector::DistSquared(A.Actor->GetActorLocation(), Around) < FVector::DistSquared(B.Actor->GetActorLocation(), Around);
	});
	static const TNumberedNames<ImprintFeet> FootA(TEXT("FootA")), FootB(TEXT("FootB"));
	int32 Foot = 0;
	for (FMover* Mover : Walkers)
	{
		AFGCharacterPlayer* Character = CastChecked<AFGCharacterPlayer>(Mover->Actor.Get());
		const USkeletalMeshComponent* Body = PlayerPart<USkeletalMeshComponent>(*Character, WinterGame::PlayerBodyProperty);
		const USkeletalMeshComponent* Mesh = Body && Body->IsVisible() ? Body : Character->GetMesh();
		if (!Mesh)
		{
			continue;
		}
		FVector Ground = ImprintPoint(*Character);
		FVector2D Slope;
		const bool bOnFloor = ImprintFloor(*Character, Ground, Slope, Ground.Z);
		const float Since = Now - Mover->ToeTime;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FName ToeBone(WinterGame::PlayerToeBones[Side]);
			const FName AnkleBone(WinterGame::PlayerAnkleBones[Side]);
			if (!Mesh->DoesSocketExist(ToeBone) || !Mesh->DoesSocketExist(AnkleBone))
			{
				continue;
			}

			//is the whole foot down
			const FVector Toe = Mesh->GetSocketLocation(ToeBone);
			const FVector Ankle = Mesh->GetSocketLocation(AnkleBone);
			const float Height = static_cast<float>(Toe.Z - Ground.Z - Slope.X * (Toe.X - Ground.X) - Slope.Y * (Toe.Y - Ground.Y));
			const double Speed = Mover->ToeTime >= 0.0f && Since > 0.0f ? FVector2D::Distance(FVector2D(Toe), Mover->ToeAt[Side]) / Since : 0.0;
			const float AnkleHeight = static_cast<float>(Ankle.Z - Ground.Z - Slope.X * (Ankle.X - Ground.X) - Slope.Y * (Ankle.Y - Ground.Y));
			const bool bFlat = bOnFloor && Height < ImprintToeDownCm && AnkleHeight < ImprintAnkleDownCm;
			const bool bLands = Mover->bToeUp[Side] && bFlat;
			if (!bOnFloor || Height > ImprintToeUpCm)
			{
				Mover->bToeUp[Side] = true;
			}
			else if (bFlat)
			{
				Mover->bToeUp[Side] = false;
			}
			Mover->ToeAt[Side] = FVector2D(Toe);

			//foot to material
			if (FMath::Min(Height, AnkleHeight - 8.0f) < ImprintToeSeenCm && Foot < ImprintFeet)
			{
				const FVector2D Forward = FVector2D(Toe - Ankle).GetSafeNormal();
				const FVector2D Heel = FVector2D(Ankle) - Forward * ImprintHeelCm;
				const FVector2D Tip = FVector2D(Toe) + Forward * ImprintToeTipCm;
				const float Kind = bFlat && (bLands || Speed < ImprintToeDragCmPerSec) ? 1.0f : 2.0f;
				Material->SetVectorParameterValue(FootA[Foot],
					FLinearColor(static_cast<float>((Heel.Y - Corner.Y) / ImprintSizeCm), static_cast<float>((Heel.X - Corner.X) / ImprintSizeCm), Kind, 0.0f));
				Material->SetVectorParameterValue(FootB[Foot],
					FLinearColor(static_cast<float>((Tip.Y - Corner.Y) / ImprintSizeCm), static_cast<float>((Tip.X - Corner.X) / ImprintSizeCm), ImprintSoleHalfCm / ImprintSizeCm, 0.0f));
				++Foot;
			}
		}
		Mover->ToeTime = Now;
	}
	for (; Foot < ImprintFeet; ++Foot)
	{
		Material->SetVectorParameterValue(FootA[Foot], FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
	}

	//update map
	const int32 Back = 1 - Front;
	Material->SetTextureParameterValue(FName(TEXT("PreviousMap")), Maps[Front].Get());
	Material->SetTextureParameterValue(FName(TEXT("Picture")), Pictures[Which].Get());
	Material->SetScalarParameterValue(FName(TEXT("PictureU")), static_cast<float>(FromX) / ImprintCells);
	Material->SetScalarParameterValue(FName(TEXT("PictureV")), static_cast<float>(FromY) / ImprintCells);
	Material->SetScalarParameterValue(FName(TEXT("PictureSpan")), static_cast<float>(Cells) / ImprintCells);
	Material->SetScalarParameterValue(FName(TEXT("ShiftU")), static_cast<float>(Shift.Y / ImprintSizeCm));
	Material->SetScalarParameterValue(FName(TEXT("ShiftV")), static_cast<float>(Shift.X / ImprintSizeCm));
	Material->SetScalarParameterValue(FName(TEXT("CameraHeight")), CameraZ + ImprintHeightBias);
	Material->SetScalarParameterValue(FName(TEXT("EmptyDepth")), ImprintDepthCm - 100.0f);
	Material->SetScalarParameterValue(FName(TEXT("Now")), Now);
	Material->SetScalarParameterValue(FName(TEXT("Lifetime")), Lifetime);
	if (bWhole)
	{
		UKismetRenderingLibrary::DrawMaterialToRenderTarget(&World, Maps[Back].Get(), Material);
		Front = Back;
	}
	else if (UMaterialInstanceDynamic* Copy = CopyMaterial.Get())
	{
		DrawPatches(World, *Maps[Back].Get(), *Material, Patches);
		Copy->SetTextureParameterValue(FName(TEXT("Source")), Maps[Back].Get());
		DrawPatches(World, *Maps[Front].Get(), *Copy, Patches);
	}
	bStamped = true;
	bFarStale = true;
}

bool FWinterImprints::FarNeedsMove(const FVector& Around) const
{
	const FVector2D Middle = FarCorner + FVector2D(ImprintFarSizeCm * 0.5f, ImprintFarSizeCm * 0.5f);
	return !bHasFarWindow || FMath::Abs(Around.X - Middle.X) > ImprintFarRecentreCm || FMath::Abs(Around.Y - Middle.Y) > ImprintFarRecentreCm;
}

//near map into far map
void FWinterImprints::UpdateFar(UWorld& World, const FVector& Around, const float Now)
{
	UMaterialInstanceDynamic* Material = FarMaterial.Get();
	if (!Material || !FarMap.IsValid() || !FarScratch.IsValid() || !Maps[Front].IsValid())
	{
		return;
	}
	const FVector2D Player(Around.X, Around.Y);
	FVector2D NewCorner = FarCorner;
	if (FarNeedsMove(Around))
	{
		NewCorner.X = FMath::RoundToDouble((Player.X - ImprintFarSizeCm * 0.5f) / ImprintFarSnapCm) * ImprintFarSnapCm;
		NewCorner.Y = FMath::RoundToDouble((Player.Y - ImprintFarSizeCm * 0.5f) / ImprintFarSnapCm) * ImprintFarSnapCm;
	}
	const FVector2D Shift = bHasFarWindow ? NewCorner - FarCorner : FVector2D::ZeroVector;
	const bool bWholeFar = !bHasFarWindow || !Shift.IsZero();
	FarCorner = NewCorner;
	bHasFarWindow = true;

	Material->SetTextureParameterValue(FName(TEXT("Previous")), FarMap.Get());
	Material->SetTextureParameterValue(FName(TEXT("Near")), Maps[Front].Get());
	Material->SetScalarParameterValue(FName(TEXT("ShiftU")), static_cast<float>(Shift.Y / ImprintFarSizeCm));
	Material->SetScalarParameterValue(FName(TEXT("ShiftV")), static_cast<float>(Shift.X / ImprintFarSizeCm));
	Material->SetScalarParameterValue(FName(TEXT("NearU")), static_cast<float>((Corner.Y - FarCorner.Y) / ImprintFarSizeCm));
	Material->SetScalarParameterValue(FName(TEXT("NearV")), static_cast<float>((Corner.X - FarCorner.X) / ImprintFarSizeCm));
	Material->SetScalarParameterValue(FName(TEXT("NearSpan")), ImprintSizeCm / ImprintFarSizeCm);
	Material->SetScalarParameterValue(FName(TEXT("Now")), Now);
	Material->SetScalarParameterValue(FName(TEXT("Lifetime")), Lifetime);

	UMaterialInstanceDynamic* Copy = CopyMaterial.Get();
	if (!Copy)
	{
		return;
	}
	TArray<FImprintPatch, TInlineAllocator<ImprintMaxPatches>> Patches;
	if (bWholeFar)
	{
		Patches.Add({ 0, 0, ImprintCells, ImprintCells });
	}
	else
	{
		const int32 X0 = FMath::FloorToInt32((Corner.Y - FarCorner.Y) / ImprintFarCellCm) - 1;
		const int32 Y0 = FMath::FloorToInt32((Corner.X - FarCorner.X) / ImprintFarCellCm) - 1;
		const int32 Span = FMath::CeilToInt32(ImprintSizeCm / ImprintFarCellCm) + 3;
		Patches.Add({ FMath::Clamp(X0, 0, ImprintCells), FMath::Clamp(Y0, 0, ImprintCells), FMath::Clamp(X0 + Span, 0, ImprintCells), FMath::Clamp(Y0 + Span, 0, ImprintCells) });
	}
	DrawPatches(World, *FarScratch.Get(), *Material, Patches);
	Copy->SetTextureParameterValue(FName(TEXT("Source")), FarScratch.Get());
	DrawPatches(World, *FarMap.Get(), *Copy, Patches);
}

//map position to material
void FWinterImprints::PushParameters(UWorld& World, const float Now)
{
	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, WinterGame::ModCollection, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			return;
		}
		Collection = Asset;
	}
	if (UMaterialParameterCollectionInstance* Instance = World.GetParameterCollectionInstance(Asset))
	{
		Instance->SetScalarParameterValue(FName(TEXT("ImprintX")), static_cast<float>(Corner.X));
		Instance->SetScalarParameterValue(FName(TEXT("ImprintY")), static_cast<float>(Corner.Y));
		Instance->SetScalarParameterValue(FName(TEXT("ImprintSize")), ImprintSizeCm);
		Instance->SetScalarParameterValue(FName(TEXT("ImprintNow")), Now);
		Instance->SetScalarParameterValue(FName(TEXT("ImprintLife")), Lifetime);
		Instance->SetScalarParameterValue(FName(TEXT("ImprintFront")), static_cast<float>(Front));
		Instance->SetScalarParameterValue(FName(TEXT("ImprintFarX")), static_cast<float>(FarCorner.X));
		Instance->SetScalarParameterValue(FName(TEXT("ImprintFarY")), static_cast<float>(FarCorner.Y));
		Instance->SetScalarParameterValue(FName(TEXT("ImprintFarSize")), bHasFarWindow ? ImprintFarSizeCm : 1.0f);
		Instance->SetScalarParameterValue(FName(TEXT("ImprintStrength")), bStamped ? 1.0f : 0.0f);
	}
}

//clear patterns
namespace
{
	//map resolution
	constexpr int32 Resolution = 2048;

	//fine + wide level
	constexpr double LevelHalfCm[2] = { 2500.0, 15000.0 };
	constexpr double LevelRecenterCm[2] = { 1000.0, 4000.0 };
	constexpr double LevelSnapCm[2] = { 200.0, 1000.0 };

	//rebuild + capture timing
	constexpr double RebuildSeconds = 1.0;

	//later ones only while things still load
	constexpr double CaptureTimes[] = { 0.15, 1.2, 3.0, 6.0 };
	constexpr float KeepTexturesSeconds = 30.0f;

	//spread over frames
	constexpr double GatherBudget = 0.0005;   //[s]

	constexpr double MovedCaptureSeconds = 0.1;

	//check interval
	constexpr float LookSeconds = 0.25f;

	//periodic check frequency
	constexpr int32 IdleRebuildsBetweenLooks = 5;

	//max copies
	constexpr int32 MaxInstances = 6000;

	//instance data slots
	constexpr int32 PrimaryColorIndex = 0;
	constexpr int32 SecondaryColorIndex = 3;
	constexpr int32 PatternDataIndex = 7;

	void DestroyCopy(const TWeakObjectPtr<UInstancedStaticMeshComponent>& Copy)
	{
		if (UInstancedStaticMeshComponent* Component = Copy.Get())
		{
			Component->DestroyComponent();
		}
	}
}

FWinterPatternMask::~FWinterPatternMask()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
}

//start
void FWinterPatternMask::Start(UWorld& World, const FWinterSettings& Settings, FWinterStencilMarker* InMarker)
{
	Marker = InMarker;
	if (bRunning)
	{
		return;
	}

	WorldPtr = &World;
	bRunning = true;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FLevel& Level = Levels[Index];
		Level.HalfCm = LevelHalfCm[Index];
		Level.RecenterCm = LevelRecenterCm[Index];
		Level.SnapCm = LevelSnapCm[Index];
		Level.bHasWindow = false;
		Level.bOnGpu = false;
		Level.Due.Reset();
	}
	bFarMoved = false;
	bHavePatterns = false;
	LastHash = 0;
	NextRebuild = 0.0;
	NextLook = FPlatformTime::Seconds() + LookSeconds;
	Shot = FShot();
	Looks.Reset();
	Gather = FGather();
	Uploads.Reset();
	PatternTextures.Reset();
	EnsureTargets();
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterPatternMask::Tick), 0.0f);

}

//stop
void FWinterPatternMask::Stop()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	if (bRunning)
	{
		bHavePatterns = false;
		PushParameters();
		for (TWeakObjectPtr<AActor>* Slot : { &PaintedActor, &PlainActor, &CameraActor })
		{
			if (AActor* Actor = Slot->Get())
			{
				if (IsValid(Actor))
				{
					Actor->Destroy();
				}
			}
		}
	}
	bRunning = false;
	Proxies.Reset();
	PaintedActor.Reset();
	PlainActor.Reset();
	CameraActor.Reset();
	Capture.Reset();
	PaintedTarget.Reset();
	PlainTarget.Reset();
	DepthTarget.Reset();
	for (FLevel& Level : Levels)
	{
		Level.Mask.Reset();
		Level.Diff.Reset();
		Level.Due.Reset();
		Level.bHasWindow = false;
		Level.bOnGpu = false;
	}
	WorldPtr.Reset();
	Collection.Reset();
	bFarMoved = false;
	bHavePatterns = false;
	Shot = FShot();
	Looks.Reset();
	Gather = FGather();
	Uploads.Reset();
	PatternTextures.Reset();
	Marker = nullptr;
}

UTexture* FWinterPatternMask::GetFarTexture() const
{
	return Levels[1].Mask.Get();
}

UTexture* FWinterPatternMask::GetNearTexture() const
{
	return Levels[0].Mask.Get();
}

//render targets + difference material
bool FWinterPatternMask::EnsureTargets()
{
	const auto MakeTarget = [](TStrongObjectPtr<UTextureRenderTarget2D>& Target, const ETextureRenderTargetFormat Format)
	{
		if (Target.IsValid())
		{
			return true;
		}
		UTextureRenderTarget2D* NewTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
		if (!NewTarget)
		{
			return false;
		}
		NewTarget->RenderTargetFormat = Format;
		NewTarget->bForceLinearGamma = Format != RTF_RGBA8;
		NewTarget->bAutoGenerateMips = false;
		NewTarget->ClearColor = FLinearColor::Black;
		NewTarget->InitAutoFormat(Resolution, Resolution);
		NewTarget->UpdateResourceImmediate(true);
		Target.Reset(NewTarget);
		return true;
	};
	bool bOk = MakeTarget(PaintedTarget, RTF_RGBA8) && MakeTarget(PlainTarget, RTF_RGBA8) && MakeTarget(DepthTarget, RTF_R32f);
	for (FLevel& Level : Levels)
	{
		bOk = MakeTarget(Level.Mask, RTF_RG16f) && bOk;
	}

	UMaterialInterface* DiffMaterial = nullptr;
	for (FLevel& Level : Levels)
	{
		if (Level.Diff.IsValid())
		{
			continue;
		}
		if (!DiffMaterial)
		{
			DiffMaterial = LoadObject<UMaterialInterface>(nullptr, WinterGame::ModPatternDiffMaterial, nullptr, LOAD_NoWarn | LOAD_Quiet);
		}
		UWorld* World = WorldPtr.Get();
		if (!DiffMaterial || !World)
		{
			static bool bWarned = false;
			if (!bWarned)
			{
				bWarned = true;
				UE_LOG(LogWinterFactory, Warning, TEXT("Pattern map: the material '%s' could not be loaded, the patterns are not kept snow free"), WinterGame::ModPatternDiffMaterial);
			}
			return false;
		}
		Level.Diff.Reset(UMaterialInstanceDynamic::Create(DiffMaterial, GetTransientPackage()));
		if (Level.Diff.IsValid())
		{
			Level.Diff->EnsureIsComplete();
		}
	}
	return bOk;
}

//copy actors + capture
bool FWinterPatternMask::EnsureCapture()
{
	UWorld* World = WorldPtr.Get();
	if (!World || !EnsureTargets())
	{
		return false;
	}

	const auto MakeActor = [World](TWeakObjectPtr<AActor>& Slot) -> AActor*
	{
		if (AActor* Existing = Slot.Get())
		{
			if (IsValid(Existing))
			{
				return Existing;
			}
		}
		FActorSpawnParameters Parameters;
		Parameters.ObjectFlags |= RF_Transient;
		Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
		if (!Actor)
		{
			return nullptr;
		}
		USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transient);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Actor->SetActorEnableCollision(false);
		Actor->SetActorTickEnabled(false);
		Slot = Actor;
		return Actor;
	};

	AActor* Painted = MakeActor(PaintedActor);
	AActor* Plain = MakeActor(PlainActor);
	AActor* Camera = MakeActor(CameraActor);
	if (!Painted || !Plain || !Camera)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("Pattern map: the actors that hold the copies could not be made, the patterns are not kept snow free"));
		return false;
	}

	if (!Capture.IsValid())
	{
		USceneCaptureComponent2D* Component = NewObject<USceneCaptureComponent2D>(Camera, NAME_None, RF_Transient);
		Component->bCaptureEveryFrame = false;
		Component->bCaptureOnMovement = false;
		Component->bAlwaysPersistRenderingState = false;
		//own buffers
		Component->bExcludeFromSceneTextureExtents = true;
		//color without lights
		Component->CaptureSource = SCS_BaseColor;
		Component->CompositeMode = SCCM_Overwrite;
		Component->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Component->ProjectionType = ECameraProjectionMode::Orthographic;
		Component->bUseCustomProjectionMatrix = true;
		//skip what doesn't show
		WinterSwitchOff(*Component, WinterCamera::ColorOff);
		Component->AttachToComponent(Camera->GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
		Component->RegisterComponent();
		Capture = Component;
	}
	return true;
}

//periodic update
bool FWinterPatternMask::Tick(float DeltaTime)
{
	UWorld* World = WorldPtr.Get();
	if (!bRunning || !World)
	{
		return true;
	}

	const APlayerController* Controller = GEngine ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (!Camera)
	{
		return true;
	}
	const FVector Where = Camera->GetCameraLocation();
	const double Now = FPlatformTime::Seconds();
	const bool bLook = Now >= NextLook;

	if (bLook)
	{
		NextLook = Now + LookSeconds;
		UpdateWindows(Where, Now);
	}
	StepUploads();
	RunDueCaptures(Now);

	if (Gather.Next != INDEX_NONE)
	{
		StepGather();
	}
	else if (bLook && Now >= NextRebuild && Uploads.IsEmpty())
	{
		NextRebuild = Now + RebuildSeconds;
		StartGather();
	}
	return true;
}

//move maps with player
void FWinterPatternMask::UpdateWindows(const FVector& Center, const double Now)
{
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FLevel& Level = Levels[Index];
		if (Level.bHasWindow && FMath::Abs(Center.X - Level.Center.X) <= Level.RecenterCm && FMath::Abs(Center.Y - Level.Center.Y) <= Level.RecenterCm)
		{
			continue;
		}
		Level.Center = FVector2D(FMath::RoundToDouble(Center.X / Level.SnapCm) * Level.SnapCm, FMath::RoundToDouble(Center.Y / Level.SnapCm) * Level.SnapCm);
		Level.bHasWindow = true;
		if (Index == 1)
		{
			bFarMoved = true;
		}
		else if (bHavePatterns)
		{
			Level.Due.Reset();
			Level.Due.Add(Now + MovedCaptureSeconds);
		}
	}
}

//copies of a component
FWinterPatternMask::FProxySet* FWinterPatternMask::FindOrMakeProxies(UInstancedStaticMeshComponent& Source)
{
	const TObjectKey<UInstancedStaticMeshComponent> Key(&Source);
	if (FProxySet* Found = Proxies.Find(Key))
	{
		if (Found->Painted.IsValid() && Found->Plain.IsValid() && Found->Floats == Source.NumCustomDataFloats)
		{
			return Found;
		}
		DestroyCopy(Found->Painted);
		DestroyCopy(Found->Plain);
		Proxies.Remove(Key);
	}

	AActor* Painted = PaintedActor.Get();
	AActor* Plain = PlainActor.Get();
	if (!Painted || !Plain)
	{
		return nullptr;
	}
	UInstancedStaticMeshComponent* A = MakeProxy(*Painted, Source, true);
	UInstancedStaticMeshComponent* B = MakeProxy(*Plain, Source, false);
	if (!A || !B)
	{
		return nullptr;
	}
	FProxySet& Set = Proxies.Add(Key);
	Set.Painted = A;
	Set.Plain = B;
	Set.Floats = Source.NumCustomDataFloats;
	return &Set;
}

//one copy with the block material
UInstancedStaticMeshComponent* FWinterPatternMask::MakeProxy(AActor& Owner, UInstancedStaticMeshComponent& Source, bool bPainted)
{
	UStaticMesh* Mesh = Source.GetStaticMesh();
	if (!Mesh || !Owner.GetRootComponent())
	{
		return nullptr;
	}

	UInstancedStaticMeshComponent* Proxy = NewObject<UInstancedStaticMeshComponent>(&Owner, NAME_None, RF_Transient);
	Proxy->SetStaticMesh(Mesh);
	Proxy->SetMobility(EComponentMobility::Movable);
	Proxy->NumCustomDataFloats = Source.NumCustomDataFloats;
	Proxy->bDisallowNanite = true;
	Proxy->ForcedLodModel = 1;
	Proxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Proxy->SetGenerateOverlapEvents(false);
	Proxy->SetCastShadow(false);
	Proxy->bAffectDistanceFieldLighting = false;
	Proxy->bAffectDynamicIndirectLighting = false;
	Proxy->bAffectIndirectLightingWhileHidden = false;
	Proxy->bVisibleInRayTracing = false;
	Proxy->bVisibleInReflectionCaptures = false;
	Proxy->bVisibleInRealTimeSkyCaptures = false;
	Proxy->bReceivesDecals = false;
	Proxy->bUseAsOccluder = false;
	Proxy->SetVisibleInSceneCaptureOnly(true);

	//pattern forced white
	const int32 Slots = FMath::Max(1, Mesh->GetStaticMaterials().Num());
	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		UMaterialInterface* Material = Source.GetMaterial(Slot);
		if (!Material)
		{
			continue;
		}
		UMaterialInstanceDynamic* Dynamic = UMaterialInstanceDynamic::Create(Material, Proxy);
		Dynamic->SetVectorParameterValue(FName(WinterGame::PatternColorParameter), FLinearColor::White);
		Dynamic->SetScalarParameterValue(FName(WinterGame::PatternOpacityParameter), 1.0f);
		Proxy->SetMaterial(Slot, Dynamic);

		//to know when they are loaded
		if (bPainted)
		{
			TArray<UTexture*> Used;
			Dynamic->GetUsedTextures(Used, EMaterialQualityLevel::Num, true, GMaxRHIFeatureLevel, true);
			for (UTexture* Texture : Used)
			{
				PatternTextures.Add(Texture);
			}
		}
	}

	Proxy->AttachToComponent(Owner.GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
	Proxy->RegisterComponent();
	return Proxy;
}

//components that can have a pattern
void FWinterPatternMask::StartGather()
{
	UWorld* World = WorldPtr.Get();
	if (!World)
	{
		return;
	}

	Gather = FGather();
	Gather.Next = 0;
	Gather.Center = Levels[1].Center;
	Gather.HalfCm = Levels[1].HalfCm;
	Gather.bMoved = bFarMoved;
	bFarMoved = false;
	Gather.Hash = 0x811C9DC5u;
	Gather.LowestZ = TNumericLimits<double>::Max();
	Gather.HighestZ = -TNumericLimits<double>::Max();

	ForEachObjectOfClass(ULightweightHierarchicalInstancedStaticMeshComponent::StaticClass(), [&](UObject* Object)
	{
		UInstancedStaticMeshComponent* Component = Cast<UInstancedStaticMeshComponent>(Object);
		if (Component && IsValid(Component) && Component->GetWorld() == World && Component->NumCustomDataFloats > PatternDataIndex)
		{
			Gather.Components.Add(Component);
		}
	}, true);
}

//find patterned blocks in range
void FWinterPatternMask::StepGather()
{
	const double Begun = FPlatformTime::Seconds();
	while (Gather.Next < Gather.Components.Num() && FPlatformTime::Seconds() - Begun < GatherBudget)
	{
		UInstancedStaticMeshComponent* Component = Gather.Components[Gather.Next++].Get();
		if (!Component || !IsValid(Component) || !Component->IsRegistered())
		{
			continue;
		}
		const int32 Floats = Component->NumCustomDataFloats;
		UStaticMesh* Mesh = Component->GetStaticMesh();
		if (Floats <= PatternDataIndex || !Mesh)
		{
			continue;
		}
		++Gather.ComponentsSeen;
		//ignore no snow
		if (Marker && Marker->IsRunning() && !Marker->GetsSnow(Mesh))
		{
			continue;
		}
		const TArray<float>& Custom = Component->PerInstanceSMCustomData;
		const int32 Count = FMath::Min(Custom.Num() / Floats, Component->PerInstanceSMData.Num());

		//only look again if changed
		FComponentLook& Look = Looks.FindOrAdd(TObjectKey<UInstancedStaticMeshComponent>(Component));
		if (Look.bLooked && Look.Patterned == 0 && Look.Instances == Count && ++Look.Skipped < IdleRebuildsBetweenLooks)
		{
			continue;
		}
		Look.bLooked = true;
		Look.Instances = Count;
		Look.Patterned = 0;
		Look.Skipped = 0;

		const FTransform& ToWorld = Component->GetComponentTransform();
		const bool bIdentity = ToWorld.Equals(FTransform::Identity, 1.e-4f);
		FCopies Copies;
		Copies.Source = Component;
		Copies.Floats = Floats;
		for (int32 Index = 0; Index < Count && Gather.Total < MaxInstances; ++Index)
		{
			if (Custom[Index * Floats + PatternDataIndex] < 0.5f)
			{
				continue;
			}
			++Look.Patterned;
			//far ones skipped before the costly transform
			const FVector Place = WinterInstanceLocation(Component->PerInstanceSMData[Index].Transform, ToWorld, bIdentity);
			if (FMath::Abs(Place.X - Gather.Center.X) > Gather.HalfCm || FMath::Abs(Place.Y - Gather.Center.Y) > Gather.HalfCm)
			{
				continue;
			}
			FTransform Transform;
			if (!Component->GetInstanceTransform(Index, Transform, /*bWorldSpace=*/true))
			{
				continue;
			}
			Copies.Transforms.Add(Transform);
			const int32 First = Copies.Customs.Num();
			Copies.Customs.Append(&Custom[Index * Floats], Floats);
			//paint black, pattern white
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				Copies.Customs[First + PrimaryColorIndex + Channel] = 0.0f;
				Copies.Customs[First + SecondaryColorIndex + Channel] = 1.0f;
			}

			//everything the copies get
			const FVector Location = Transform.GetLocation();
			const FQuat Rotation = Transform.GetRotation();
			const FVector Scale = Transform.GetScale3D();
			const double Placed[] = { Location.X, Location.Y, Location.Z, Rotation.X, Rotation.Y, Rotation.Z, Rotation.W, Scale.X, Scale.Y, Scale.Z };
			Copies.Sum = FCrc::MemCrc32(Placed, sizeof(Placed), Copies.Sum);
			Copies.Sum = FCrc::MemCrc32(&Copies.Customs[First], Floats * sizeof(float), Copies.Sum);

			Gather.LowestZ = FMath::Min(Gather.LowestZ, Location.Z);
			Gather.HighestZ = FMath::Max(Gather.HighestZ, Location.Z);
			++Gather.Total;
		}
		if (Copies.Transforms.Num() > 0)
		{
			Gather.Hash = HashCombineFast(Gather.Hash, GetTypeHash(Component));
			Gather.Hash = HashCombineFast(Gather.Hash, Copies.Sum);
			Gather.Found.Add(MoveTemp(Copies));
		}
	}

	if (Gather.Next >= Gather.Components.Num())
	{
		FinishGather();
		Gather = FGather();
	}
}

//queue the copies that changed
void FWinterPatternMask::FinishGather()
{
	//clean up
	if (Looks.Num() > Gather.ComponentsSeen * 2 + 32)
	{
		for (auto It = Looks.CreateIterator(); It; ++It)
		{
			if (!It->Key.ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}

	//skip if nothing changed
	uint32 Hash = HashCombineFast(Gather.Hash, GetTypeHash(Gather.Center.X));
	Hash = HashCombineFast(Hash, GetTypeHash(Gather.Center.Y));
	Hash = HashCombineFast(Hash, static_cast<uint32>(Gather.Total));
	if (!Gather.bMoved && Hash == LastHash)
	{
		return;
	}

	//no patterns left
	if (Gather.Total == 0)
	{
		LastHash = Hash;
		for (auto& Pair : Proxies)
		{
			DestroyCopy(Pair.Value.Painted);
			DestroyCopy(Pair.Value.Plain);
		}
		Proxies.Reset();
		PatternTextures.Reset();
		bHavePatterns = false;
		for (FLevel& Level : Levels)
		{
			Level.Due.Reset();
		}
		Shot = FShot();
		PushParameters();
		return;
	}
	if (!EnsureCapture())
	{
		return;
	}
	LastHash = Hash;

	//remove unused copies
	TSet<TObjectKey<UInstancedStaticMeshComponent>> Used;
	for (const FCopies& Copies : Gather.Found)
	{
		Used.Add(TObjectKey<UInstancedStaticMeshComponent>(Copies.Source.Get()));
	}
	for (auto It = Proxies.CreateIterator(); It; ++It)
	{
		if (!Used.Contains(It.Key()))
		{
			DestroyCopy(It.Value().Painted);
			DestroyCopy(It.Value().Plain);
			It.RemoveCurrent();
		}
	}

	for (FCopies& Copies : Gather.Found)
	{
		const FProxySet* Set = Proxies.Find(TObjectKey<UInstancedStaticMeshComponent>(Copies.Source.Get()));
		if (!Set || !Set->Painted.IsValid() || !Set->Plain.IsValid() || Set->Floats != Copies.Floats || Set->Sum != Copies.Sum)
		{
			Uploads.Add(MoveTemp(Copies));
		}
	}

	//retake half done pictures
	Shot = FShot();
	CaptureHeightCm = static_cast<float>(Gather.HighestZ + 3000.0);
	CaptureDepthCm = static_cast<float>((Gather.HighestZ - Gather.LowestZ) + 6000.0);
	bHavePatterns = true;
	if (Uploads.IsEmpty())
	{
		PlanCaptures();
	}
}

//a few components a frame
void FWinterPatternMask::StepUploads()
{
	if (Uploads.IsEmpty())
	{
		return;
	}
	while (!Uploads.IsEmpty() && WinterAskFrame(EWinterWork::PatternCopies, WinterShare::PatternCopy))
	{
		const FCopies Copies = Uploads.Pop();
		UInstancedStaticMeshComponent* Source = Copies.Source.Get();
		FProxySet* Set = Source && IsValid(Source) ? FindOrMakeProxies(*Source) : nullptr;
		if (!Set || Set->Floats != Copies.Floats)
		{
			continue;
		}
		WinterUseFrame(WinterShare::PatternCopy);
		const int32 Floats = Copies.Floats;
		const int32 Count = Copies.Transforms.Num();
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			UInstancedStaticMeshComponent* Proxy = Pass == 0 ? Set->Painted.Get() : Set->Plain.Get();
			if (!Proxy)
			{
				continue;
			}
			Proxy->ClearInstances();
			Proxy->AddInstances(Copies.Transforms, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true, /*bUpdateNavigation=*/false);
			TArray<float> Row;
			Row.SetNumUninitialized(Floats);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				FMemory::Memcpy(Row.GetData(), &Copies.Customs[Index * Floats], Floats * sizeof(float));
				if (Pass == 1)
				{
					Row[PatternDataIndex] = 0.0f;
				}
				Proxy->SetCustomData(Index, TArrayView<const float>(Row), false);
			}
			Proxy->MarkRenderStateDirty();
		}
		Set->Sum = Copies.Sum;
	}
	if (Uploads.IsEmpty())
	{
		PlanCaptures();
	}
}

//pictures of the new copies
void FWinterPatternMask::PlanCaptures()
{
	for (const TWeakObjectPtr<UTexture>& Texture : PatternTextures)
	{
		if (UTexture* Loaded = Texture.Get())
		{
			Loaded->SetForceMipLevelsToBeResident(KeepTexturesSeconds);
		}
	}

	const double Now = FPlatformTime::Seconds();
	for (FLevel& Level : Levels)
	{
		Level.Due.Reset();
		for (const double After : CaptureTimes)
		{
			Level.Due.Add(Now + After);
		}
	}
}

bool FWinterPatternMask::IsStillLoading()
{
	for (const TWeakObjectPtr<UTexture>& Texture : PatternTextures)
	{
		UTexture* Loading = Texture.Get();
		if (Loading && !Loading->IsFullyStreamedIn())
		{
			return true;
		}
	}
	for (const auto& Pair : Proxies)
	{
		const UInstancedStaticMeshComponent* Painted = Pair.Value.Painted.Get();
		const UInstancedStaticMeshComponent* Plain = Pair.Value.Plain.Get();
		if ((Painted && Painted->IsPSOPrecaching()) || (Plain && Plain->IsPSOPrecaching()))
		{
			return true;
		}
	}
	return false;
}

//one map at a time
void FWinterPatternMask::RunDueCaptures(const double Now)
{
	//not of half filled copies
	if (!bHavePatterns || !Uploads.IsEmpty())
	{
		return;
	}
	for (int32 Index = 0; Index < 2 && Shot.Level == INDEX_NONE; ++Index)
	{
		FLevel& Level = Levels[Index];
		if (Level.Due.Num() > 0 && Now >= Level.Due[0])
		{
			Level.Due.RemoveAt(0);
			//everything there: no later ones needed
			if (!IsStillLoading())
			{
				Level.Due.Reset();
			}
			Shot = { Index, 0, Level.Center, CaptureHeightCm, CaptureDepthCm };
		}
	}
	if (Shot.Level != INDEX_NONE && WinterTakeFrame(EWinterWork::PatternPictures, WinterShare::Picture))
	{
		TakePicture();
	}
}

//next picture
void FWinterPatternMask::TakePicture()
{
	UWorld* World = WorldPtr.Get();
	USceneCaptureComponent2D* Component = Capture.Get();
	FLevel& Level = Levels[Shot.Level];
	UTextureRenderTarget2D* Painted = PaintedTarget.Get();
	UTextureRenderTarget2D* Plain = PlainTarget.Get();
	UTextureRenderTarget2D* Depth = DepthTarget.Get();
	UTextureRenderTarget2D* Mask = Level.Mask.Get();
	UMaterialInstanceDynamic* Diff = Level.Diff.Get();
	if (!World || !Component || !Painted || !Plain || !Depth || !Mask || !Diff)
	{
		Shot = FShot();
		return;
	}

	const double Half = Level.HalfCm;
	Component->SetWorldLocationAndRotation(FVector(Shot.Center.X, Shot.Center.Y, Shot.HeightCm), FRotator(-90.0, 0.0, 0.0));
	Component->OrthoWidth = static_cast<float>(Half * 2.0);
	Component->CustomProjectionMatrix = FReversedZOrthoMatrix(static_cast<float>(Half), static_cast<float>(Half), 1.0f / FMath::Max(Shot.DepthCm, 1.0f), 0.0f);

	//with, without, depth: one a frame
	switch (Shot.Picture++)
	{
	case 0:
		RenderInto(PaintedActor.Get(), Painted);
		return;
	case 1:
		RenderInto(PlainActor.Get(), Plain);
		return;
	default:
		Component->CaptureSource = SCS_SceneDepth;
		RenderInto(PlainActor.Get(), Depth);
		Component->CaptureSource = SCS_BaseColor;
		break;
	}

	//pictures into map
	Diff->SetTextureParameterValue(FName(TEXT("PaintedPicture")), Painted);
	Diff->SetTextureParameterValue(FName(TEXT("PlainPicture")), Plain);
	Diff->SetTextureParameterValue(FName(TEXT("DepthPicture")), Depth);
	Diff->SetScalarParameterValue(FName(TEXT("EmptyDepth")), Shot.DepthCm - 100.0f);
	UKismetRenderingLibrary::DrawMaterialToRenderTarget(World, Mask, Diff);

	Level.Origin = FVector2D(Shot.Center.X - Half, Shot.Center.Y - Half);
	Level.bOnGpu = true;
	Level.TopZ = Shot.HeightCm;
	Shot = FShot();
	PushParameters();
}

//render one actor
void FWinterPatternMask::RenderInto(AActor* Owner, UTextureRenderTarget2D* Target)
{
	USceneCaptureComponent2D* Component = Capture.Get();
	if (!Component || !Owner || !Target)
	{
		return;
	}
	Component->ShowOnlyActors.Reset();
	Component->ShowOnlyActors.Add(Owner);
	Component->TextureTarget = Target;
	Component->CaptureScene();
}

//map position to material
void FWinterPatternMask::PushParameters()
{
	UWorld* World = WorldPtr.Get();
	if (!World)
	{
		return;
	}
	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, WinterGame::ModCollection, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("Material parameter collection '%s' could not be loaded: the pattern map has no effect"), WinterGame::ModCollection);
			return;
		}
		Collection = Asset;
	}
	UMaterialParameterCollectionInstance* Instance = World->GetParameterCollectionInstance(Asset);
	if (!Instance)
	{
		return;
	}
	static const TCHAR* const Prefixes[2] = { TEXT("GroundPatternNear"), TEXT("GroundPattern") };
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const FLevel& Level = Levels[Index];
		const bool bOn = bHavePatterns && Level.bOnGpu;
		const FString Prefix = Prefixes[Index];
		Instance->SetScalarParameterValue(FName(*(Prefix + TEXT("X"))), bOn ? static_cast<float>(Level.Origin.X) : 0.0f);
		Instance->SetScalarParameterValue(FName(*(Prefix + TEXT("Y"))), bOn ? static_cast<float>(Level.Origin.Y) : 0.0f);
		Instance->SetScalarParameterValue(FName(*(Prefix + TEXT("Size"))), bOn ? static_cast<float>(Level.HalfCm * 2.0) : 1.0f);
		Instance->SetScalarParameterValue(FName(*(Prefix + TEXT("Strength"))), bOn ? 1.0f : 0.0f);
		Instance->SetScalarParameterValue(FName(*(Prefix + TEXT("Top"))), bOn ? Level.TopZ : 0.0f);
	}
}
