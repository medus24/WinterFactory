#include "WinterRainMap.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGRainOcclusionActor.h"
#include "FGSkySphere.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "Math/OrthoMatrix.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Tickable.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"
#include "WinterCore.h"

namespace
{
	//parameters of MPC_Winter
	const FName RoofCentreParameter(TEXT("CoverRoofCentre"));
	const FName RoofAxesParameter(TEXT("CoverRoofAxes"));
	const FName TerrainParameter(TEXT("CoverTerrain"));
	const FName WideCentreParameter(TEXT("CoverWideCentre"));
	const FName GridParameter(TEXT("CoverGrid"));
	const FName TerrainZParameter(TEXT("CoverTerrainZ"));

	//wide picture
	constexpr int32 WideTexels = 2048;
	constexpr float WideLeastWidth = 60000.0f;
	constexpr float WideStep = 5000.0f;
	//camera height
	constexpr float WideHeightSlack = 2500.0f;
	//faded border of the shader
	constexpr float WideUsable = 0.96f;
	//wide camera depth
	constexpr float WideDepth = 65000.0f;

	//game's building map threshold
	constexpr float FillIntensity = 0.011f;

	//building map every 0.5 s
	constexpr int32 FillEvery = 2;

	//wide picture width
	float WideWidth(const float Range)
	{
		return FMath::Max(2.0f * (Range + WideStep) / WideUsable, WideLeastWidth);
	}

	//local player, not in menu
	bool PlayerPlace(const UWorld& Owner, FVector& OutWhere)
	{
		const APlayerController* Controller = Owner.GetFirstPlayerController();
		const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
		if (!Pawn || Pawn->IsA<ADefaultPawn>())
		{
			return false;
		}
		OutWhere = Pawn->GetActorLocation();
		return true;
	}

}

//lookups kept between calls
UObject* FWinterRainMap::GetRainRendering(const UWorld& Owner)
{
	if (UObject* Cached = CachedRainSubsystem.Get())
	{
		return Cached;
	}
	UClass* Class = FindObject<UClass>(nullptr, WinterGame::RainRenderingClass);
	UObject* Subsystem = (Class && Class->IsChildOf(UWorldSubsystem::StaticClass())) ? Owner.GetSubsystemBase(Class) : nullptr;
	if (Subsystem)
	{
		CachedRainSubsystem = Subsystem;
	}
	return Subsystem;
}

void FWinterRainMap::EnsureRainReflection(UClass* Class)
{
	if (!Class || CachedRainClass.Get() == Class)
	{
		return;
	}
	CachedRainClass = Class;
	CachedRainIntensityFn = Class->FindFunctionByName(FName(WinterGame::RainIntensityFunction));
	CachedSetRainIntensityFn = Class->FindFunctionByName(FName(WinterGame::SetRainIntensityFunction));
	CachedSetRainContextProp = nullptr;
	CachedSetRainValueProp = nullptr;
	if (CachedSetRainIntensityFn)
	{
		for (TFieldIterator<FProperty> It(CachedSetRainIntensityFn); It; ++It)
		{
			CachedSetRainContextProp = CachedSetRainContextProp ? CachedSetRainContextProp : CastField<FObjectPropertyBase>(*It);
			CachedSetRainValueProp = CachedSetRainValueProp ? CachedSetRainValueProp : CastField<FFloatProperty>(*It);
		}
	}
}

bool FWinterRainMap::ReadRainCached(UObject& Rain, float& OutIntensity)
{
	EnsureRainReflection(Rain.GetClass());
	if (!CachedRainIntensityFn || CachedRainIntensityFn->ParmsSize != sizeof(float))
	{
		return false;
	}
	Rain.ProcessEvent(CachedRainIntensityFn, &OutIntensity);
	return true;
}

bool FWinterRainMap::WriteRainCached(UObject& Rain, UWorld& Owner, const float Intensity)
{
	EnsureRainReflection(Rain.GetClass());
	if (!CachedSetRainIntensityFn || !CachedSetRainContextProp || !CachedSetRainValueProp)
	{
		return false;
	}
	FStructOnScope Arguments(CachedSetRainIntensityFn);
	CachedSetRainContextProp->SetObjectPropertyValue_InContainer(Arguments.GetStructMemory(), &Owner);
	CachedSetRainValueProp->SetPropertyValue_InContainer(Arguments.GetStructMemory(), Intensity);
	Rain.ProcessEvent(CachedSetRainIntensityFn, Arguments.GetStructMemory());
	return true;
}

FWinterRainMap::~FWinterRainMap()
{
	Stop();
}

//start
void FWinterRainMap::Start(UWorld& InWorld)
{
	if (bRunning)
	{
		return;
	}
	World = &InWorld;
	Updates = 0;
	bWarned = false;
	bWideStale = true;
	bShapesStale = true;
	bRecheck = false;
	bLoading = false;
	bFillDue = false;
	bRoofShapesDirty = true;
	bFillLocationValid = false;
	LastFillLocation = FVector::ZeroVector;
	LastFillTime = -100.0;
	WideRange = 0.0f;
	PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWinterRainMap::OnPostActorTick);
	JobHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterRainMap::RunJobs), 0.0f);
	bRunning = true;
}

//stop, the materials then see no maps
void FWinterRainMap::Stop()
{
	if (!bRunning)
	{
		return;
	}
	FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
	PostTickHandle.Reset();
	FTSTicker::RemoveTicker(JobHandle);
	JobHandle.Reset();

	UWorld* Owner = World.Get();
	UMaterialParameterCollection* Asset = Collection.Get();
	if (Owner && Asset && !Owner->bIsTearingDown)
	{
		if (UMaterialParameterCollectionInstance* Instance = Owner->GetParameterCollectionInstance(Asset))
		{
			Instance->SetVectorParameterValue(RoofCentreParameter, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
			Instance->SetVectorParameterValue(TerrainParameter, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
			Instance->SetVectorParameterValue(WideCentreParameter, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
			Instance->SetVectorParameterValue(GridParameter, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		}
	}

	if (Owner && !Owner->bIsTearingDown && WideActor.IsValid())
	{
		WideActor->Destroy();
	}
	WideActor.Reset();
	WideCapture.Reset();
	WideTarget.Reset();
	Shapes.Stop();
	for (TStrongObjectPtr<UTexture2D>& Tile : GroundTiles)
	{
		Tile.Reset();
	}
	GroundCell = 0.0f;

	TerrainTile.Reset();
	TerrainManager.Reset();
	Capture.Reset();
	World.Reset();
	bRunning = false;
	bFillDue = false;
	bRoofShapesDirty = true;
	bFillLocationValid = false;
	LastFillLocation = FVector::ZeroVector;
	LastFillTime = -100.0;
	bMpcPushed = false;
	CachedRainSubsystem.Reset();
	CachedRainClass.Reset();
	CachedRainIntensityFn = nullptr;
	CachedSetRainIntensityFn = nullptr;
	CachedSetRainContextProp = nullptr;
	CachedSetRainValueProp = nullptr;
	CachedTerrainClass.Reset();
	CachedTerrainLookupFn = nullptr;
	CachedTerrainCellProp = nullptr;
	CachedTerrainOverProp = nullptr;
	CachedTerrainEmptyProp = nullptr;
	CachedTerrainFromProp = nullptr;
	CachedTerrainCentreProp = nullptr;
	CachedTerrainResultProp = nullptr;
}

UTexture* FWinterRainMap::GetRoofMap() const
{
	const USceneCaptureComponent2D* Component = Capture.Get();
	return Component ? Component->TextureTarget : nullptr;
}

UTexture* FWinterRainMap::GetTerrainMap() const
{
	return TerrainTile.Get();
}

UTexture* FWinterRainMap::GetWideMap() const
{
	return WideCapture.IsValid() ? WideTarget.Get() : nullptr;
}

UTexture* FWinterRainMap::GetGroundTile(const int32 Index) const
{
	return GroundCell > 0.0f ? GroundTiles[Index].Get() : nullptr;
}

//periodic
void FWinterRainMap::Update(const float Range)
{
	UWorld* Owner = World.Get();
	FVector Where;
	if (!Owner || !Owner->HasBegunPlay() || !PlayerPlace(*Owner, Where))
	{
		return;
	}

	FindCapture(*Owner);
	bFillDue |= Updates % FillEvery == 0;
	FindTerrainTile(*Owner, Where);
	FindGroundTiles(*Owner, Where);
	//things still arriving after a load can be missed: all of it once more
	const bool bSettle = WinterSettleCheck(Updates);
	bRecheck |= bSettle;
	//nothing found by then: spread over frames from here
	bLoading &= !bSettle;
	if (!Shapes.IsBusy())
	{
		if (bRecheck)
		{
			bRecheck = false;
			Shapes.Forget();
			bWideStale = true;
			bRoofShapesDirty = true;
		}
		Shapes.Begin(*Owner, FVector2D(Where.X, Where.Y), 0.5f * WideWidth(Range) + WideStep, bShapesStale);
		//no list: watch the meshes
		bWideStale |= bShapesStale && !Shapes.IsAvailable();
		bShapesStale = false;
	}
	WideRange = Range;

	++Updates;
}

bool FWinterRainMap::RunJobs(float /*DeltaTime*/)
{
	UWorld* Owner = World.Get();
	FVector Where;
	if (WideRange <= 0.0f || !Owner || !Owner->HasBegunPlay() || !PlayerPlace(*Owner, Where))
	{
		return true;
	}
	if (bFillDue)
	{
		FillRoofMap(*Owner, Where);
	}
	UpdateWideMap(*Owner, Where, WideRange);
	return true;
}

//fake a little rain to update the game's map
void FWinterRainMap::FillRoofMap(UWorld& Owner, const FVector& Where)
{
	const double Now = FPlatformTime::Seconds();
	const bool bMoved = !bFillLocationValid || FVector::DistSquared(Where, LastFillLocation) > 200.0 * 200.0;
	const bool bHeartbeat = (Now - LastFillTime) > 10.0;
	if (!bRoofShapesDirty && !bMoved && !bHeartbeat)
	{
		bFillDue = false;
		return;
	}

	URainOcclusionWorldSubsystem* Occlusion = Owner.GetSubsystem<URainOcclusionWorldSubsystem>();
	UObject* Rain = GetRainRendering(Owner);
	float Intensity = 0.0f;
	if (!Occlusion || !Rain || !ReadRainCached(*Rain, Intensity))
	{
		if (!bWarned)
		{
			bWarned = true;
			UE_LOG(LogWinterFactory, Warning, TEXT("Cover: the game's rain system was not found (occlusion %s, rain rendering %s): buildings do not keep the snow off"),
				Occlusion ? TEXT("ok") : TEXT("MISSING"), Rain ? TEXT("ok") : TEXT("MISSING"));
		}
		bFillDue = false;
		return;
	}

	const auto MarkFilled = [&]()
	{
		LastFillLocation = Where;
		bFillLocationValid = true;
		LastFillTime = Now;
		bRoofShapesDirty = false;
		bFillDue = false;
	};

	//it rains: the game does it itself
	if (Intensity > 0.01f)
	{
		MarkFilled();
		return;
	}

	if (!WinterTakeFrame(EWinterWork::CoverPictures, WinterShare::Picture))
	{
		return;
	}
	bFillDue = false;
	if (WriteRainCached(*Rain, Owner, FillIntensity))
	{
		//private there, public in base
		static_cast<FTickableGameObject*>(Occlusion)->Tick(0.0f);
		WriteRainCached(*Rain, Owner, Intensity);
		MarkFilled();
	}
}

void FWinterRainMap::FindCapture(UWorld& Owner)
{
	if (Capture.IsValid())
	{
		return;
	}
	for (TActorIterator<AFGSkySphere> It(&Owner); It; ++It)
	{
		const FObjectProperty* Property = FindFProperty<FObjectProperty>(It->GetClass(), FName(WinterGame::RainCaptureProperty));
		Capture = Property ? Cast<USceneCaptureComponent2D>(Property->GetObjectPropertyValue_InContainer(*It)) : nullptr;
		if (Capture.IsValid())
		{
			return;
		}
	}
}

//asks the game for the tile of a place
bool FWinterRainMap::LookUpTile(const FVector& Where, UTexture2D*& OutTile, FVector2D& OutCentre, float& OutCell, float& OutSpan, UTexture2D*& OutEmpty) const
{
	AActor* Manager = TerrainManager.Get();
	if (!Manager)
	{
		return false;
	}

	UClass* ManagerClass = Manager->GetClass();
	if (CachedTerrainClass.Get() != ManagerClass)
	{
		CachedTerrainClass = ManagerClass;
		CachedTerrainCellProp = FindFProperty<FFloatProperty>(ManagerClass, FName(WinterGame::TerrainCellProperty));
		CachedTerrainOverProp = FindFProperty<FFloatProperty>(ManagerClass, FName(WinterGame::TerrainOverProperty));
		CachedTerrainEmptyProp = FindFProperty<FObjectProperty>(ManagerClass, FName(WinterGame::TerrainEmptyProperty));
		CachedTerrainLookupFn = ManagerClass->FindFunctionByName(FName(WinterGame::TerrainLookupFunction));
		CachedTerrainFromProp = CachedTerrainLookupFn ? FindFProperty<FStructProperty>(CachedTerrainLookupFn, TEXT("WorldPosition")) : nullptr;
		CachedTerrainCentreProp = CachedTerrainLookupFn ? FindFProperty<FStructProperty>(CachedTerrainLookupFn, TEXT("GridCellWPLocation")) : nullptr;
		CachedTerrainResultProp = CachedTerrainLookupFn ? CastField<FObjectProperty>(CachedTerrainLookupFn->GetReturnProperty()) : nullptr;
	}

	if (!CachedTerrainCellProp || !CachedTerrainOverProp || !CachedTerrainLookupFn || !CachedTerrainFromProp || !CachedTerrainCentreProp || !CachedTerrainResultProp
		|| CachedTerrainFromProp->GetElementSize() != sizeof(FVector) || CachedTerrainCentreProp->GetElementSize() != sizeof(FVector))
	{
		return false;
	}

	FStructOnScope Arguments(CachedTerrainLookupFn);
	uint8* Memory = Arguments.GetStructMemory();
	*CachedTerrainFromProp->ContainerPtrToValuePtr<FVector>(Memory) = Where;
	Manager->ProcessEvent(CachedTerrainLookupFn, Memory);

	OutEmpty = CachedTerrainEmptyProp ? Cast<UTexture2D>(CachedTerrainEmptyProp->GetObjectPropertyValue_InContainer(Manager)) : nullptr;
	OutTile = Cast<UTexture2D>(CachedTerrainResultProp->GetObjectPropertyValue_InContainer(Memory));
	//the black tile stands for "nothing here"
	if (!OutTile || OutTile == OutEmpty)
	{
		return false;
	}
	const FVector Found = *CachedTerrainCentreProp->ContainerPtrToValuePtr<FVector>(Memory);
	OutCentre = FVector2D(Found.X, Found.Y);
	OutCell = CachedTerrainCellProp->GetPropertyValue_InContainer(Manager);
	OutSpan = OutCell + CachedTerrainOverProp->GetPropertyValue_InContainer(Manager);
	return true;
}

//keep the tile while in its cell
void FWinterRainMap::FindTerrainTile(UWorld& Owner, const FVector& Where)
{
	if (TerrainTile.IsValid() && FMath::Abs(Where.X - TerrainCentre.X) <= 0.5f * TerrainCell && FMath::Abs(Where.Y - TerrainCentre.Y) <= 0.5f * TerrainCell)
	{
		return;
	}
	TerrainTile.Reset();

	if (!TerrainManager.IsValid())
	{
		for (TActorIterator<AActor> It(&Owner, AFGStaticWorldRainOcclusionManager::StaticClass()); It; ++It)
		{
			TerrainManager = *It;
			break;
		}
	}

	UTexture2D* Tile = nullptr;
	UTexture2D* Empty = nullptr;
	if (LookUpTile(Where, Tile, TerrainCentre, TerrainCell, TerrainSpan, Empty))
	{
		TerrainTile.Reset(Tile);
	}
}

//four terrain tiles
void FWinterRainMap::FindGroundTiles(UWorld& Owner, const FVector& Where)
{
	if (!TerrainTile.IsValid())
	{
		//out at sea: keep the last
		return;
	}
	const FVector2D Side(Where.X >= TerrainCentre.X ? 0.5 : -0.5, Where.Y >= TerrainCentre.Y ? 0.5 : -0.5);
	const FVector2D Corner = TerrainCentre + Side * TerrainCell;
	if (GroundCell > 0.0f && Corner.Equals(GroundCorner, 1.0))
	{
		return;
	}

	UTexture2D* Tiles[4] = {};
	UTexture2D* Empty = nullptr;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FVector2D Middle = Corner + FVector2D((Index & 1) ? 0.5 : -0.5, (Index & 2) ? 0.5 : -0.5) * TerrainCell;
		FVector2D Centre;
		float Cell = 0.0f;
		float Span = 0.0f;
		if (!LookUpTile(FVector(Middle.X, Middle.Y, Where.Z), Tiles[Index], Centre, Cell, Span, Empty))
		{
			Tiles[Index] = Empty;
		}
		if (!Tiles[Index])
		{
			GroundCell = 0.0f;
			return;
		}
	}
	for (int32 Index = 0; Index < 4; ++Index)
	{
		GroundTiles[Index].Reset(Tiles[Index]);
	}
	GroundCorner = Corner;
	GroundCell = TerrainCell;
	GroundSpan = TerrainSpan;
}

//own wide camera
bool FWinterRainMap::EnsureWideCapture(UWorld& Owner, const USceneCaptureComponent2D& Game)
{
	if (WideCapture.IsValid() && WideTarget.IsValid())
	{
		return true;
	}
	const UTextureRenderTarget2D* GameTarget = Game.TextureTarget;
	if (!GameTarget)
	{
		return false;
	}

	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
	Target->RenderTargetFormat = GameTarget->RenderTargetFormat;
	Target->ClearColor = GameTarget->ClearColor;
	Target->bForceLinearGamma = true;
	Target->bAutoGenerateMips = false;
	Target->AddressX = TA_Clamp;
	Target->AddressY = TA_Clamp;
	Target->InitAutoFormat(WideTexels, WideTexels);
	Target->UpdateResourceImmediate(true);

	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = Owner.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
	if (!Actor)
	{
		return false;
	}
	USceneCaptureComponent2D* Component = NewObject<USceneCaptureComponent2D>(Actor, NAME_None, RF_Transient);
	Actor->SetRootComponent(Component);

	Component->bCaptureEveryFrame = false;
	Component->bCaptureOnMovement = false;
	Component->bAlwaysPersistRenderingState = false;
	//own buffers
	Component->bExcludeFromSceneTextureExtents = true;
	Component->ProjectionType = Game.ProjectionType;
	Component->CaptureSource = Game.CaptureSource;
	Component->CompositeMode = Game.CompositeMode;
	Component->PrimitiveRenderMode = Game.PrimitiveRenderMode;
	WinterSwitchOff(*Component, WinterCamera::DepthOff);
	Component->LODDistanceFactor = Game.LODDistanceFactor;
	Component->MaxViewDistanceOverride = Game.MaxViewDistanceOverride;
	//own projection
	Component->bAutoCalculateOrthoPlanes = false;
	Component->bUpdateOrthoPlanes = false;
	Component->bUseCustomProjectionMatrix = true;
	Component->TextureTarget = Target;
	Component->RegisterComponent();

	WideActor = Actor;
	WideCapture = Component;
	WideTarget.Reset(Target);
	bWideStale = true;
	return true;
}

//retake picture
void FWinterRainMap::UpdateWideMap(UWorld& Owner, const FVector& Where, const float Range)
{
	const USceneCaptureComponent2D* Game = Capture.Get();
	if (!Game || !EnsureWideCapture(Owner, *Game))
	{
		return;
	}
	USceneCaptureComponent2D* Component = WideCapture.Get();

	const float Width = WideWidth(Range);
	const FVector Centre = Component->GetComponentLocation();
	//only has to stay above
	const double Height = Game->GetComponentLocation().Z;
	const bool bMoved = FMath::Abs(Where.X - Centre.X) > WideStep || FMath::Abs(Where.Y - Centre.Y) > WideStep || Centre.Z < Height || Centre.Z > Height + 2.0 * WideHeightSlack;
	if (!bWideStale && !bMoved && FMath::IsNearlyEqual(Component->OrthoWidth, Width, 1.0f))
	{
		return;
	}
	//camera moves with its picture
	if (!WinterTakeFrame(EWinterWork::CoverPictures, WinterShare::Picture))
	{
		return;
	}

	//snap to texels
	const double Texel = double(Width) / WideTexels;
	Component->OrthoWidth = Width;
	Component->CustomProjectionMatrix = FReversedZOrthoMatrix(Width * 0.5f, Width * 0.5f, 1.0f / WideDepth, 0.0f);
	Component->SetWorldLocationAndRotation(FVector(FMath::RoundToDouble(Where.X / Texel) * Texel, FMath::RoundToDouble(Where.Y / Texel) * Texel, Height + WideHeightSlack), Game->GetComponentQuat());
	if (Shapes.IsAvailable())
	{
		Shapes.ShowIn(*Component);
	}
	else
	{
		Component->ShowOnlyActors = Game->ShowOnlyActors;
		Component->ShowOnlyComponents = Game->ShowOnlyComponents;
	}
	Component->HiddenActors = Game->HiddenActors;
	Component->HiddenComponents = Game->HiddenComponents;
	Component->CaptureSceneDeferred();
	bWideStale = false;
}

//after the sky, before drawing
void FWinterRainMap::OnPostActorTick(UWorld* TickedWorld, ELevelTick /*TickType*/, const float /*DeltaSeconds*/)
{
	UWorld* Owner = World.Get();
	if (!Owner || TickedWorld != Owner)
	{
		return;
	}
	const bool bShapesStepped = Shapes.Step(*Owner, bLoading);
	//the buildings are in
	bLoading &= !bShapesStepped;
	bWideStale |= bShapesStepped;
	bRoofShapesDirty |= bShapesStepped;
	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, WinterGame::ModCollection, nullptr, LOAD_NoWarn | LOAD_Quiet);
		Collection = Asset;
	}
	UMaterialParameterCollectionInstance* Instance = Asset ? Owner->GetParameterCollectionInstance(Asset) : nullptr;
	if (!Instance)
	{
		return;
	}

	//width 0 = no map
	FLinearColor Centre(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor Axes(0.0f, 1.0f, 1.0f, 0.0f);
	const USceneCaptureComponent2D* Component = Capture.Get();
	if (Component && Component->TextureTarget)
	{
		const FVector Where = Component->GetComponentLocation();
		const FVector Right = Component->GetRightVector();
		const FVector Up = Component->GetUpVector();
		Centre = FLinearColor(Where.X, Where.Y, Where.Z, Component->OrthoWidth);
		Axes = FLinearColor(Right.X, Right.Y, Up.X, Up.Y);
	}
	const FLinearColor Terrain = TerrainTile.IsValid()
		? FLinearColor(TerrainCentre.X, TerrainCentre.Y, TerrainSpan, WinterGame::TerrainCaptureZ)
		: FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);

	//ground maps
	FLinearColor Wide(0.0f, 0.0f, 0.0f, 0.0f);
	if (const USceneCaptureComponent2D* Own = WideCapture.Get())
	{
		const FVector Where = Own->GetComponentLocation();
		Wide = FLinearColor(Where.X, Where.Y, Where.Z, Own->OrthoWidth);
	}
	const FLinearColor Grid = GroundCell > 0.0f
		? FLinearColor(GroundCorner.X, GroundCorner.Y, GroundSpan, GroundCell)
		: FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);

	const auto SetVecIfChanged = [Instance, bInit = !bMpcPushed](const FName& ParamName, FLinearColor& CachedValue, const FLinearColor& NewValue)
	{
		if (bInit || !NewValue.Equals(CachedValue))
		{
			Instance->SetVectorParameterValue(ParamName, NewValue);
			CachedValue = NewValue;
		}
	};
	SetVecIfChanged(RoofCentreParameter, LastRoofCentre, Centre);
	SetVecIfChanged(RoofAxesParameter, LastRoofAxes, Axes);
	SetVecIfChanged(TerrainParameter, LastTerrain, Terrain);
	SetVecIfChanged(WideCentreParameter, LastWide, Wide);
	SetVecIfChanged(GridParameter, LastGrid, Grid);
	if (!bMpcPushed)
	{
		Instance->SetScalarParameterValue(TerrainZParameter, WinterGame::TerrainCaptureZ);
		bMpcPushed = true;
	}
}
