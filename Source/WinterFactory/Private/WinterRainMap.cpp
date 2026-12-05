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

	//game's rain rendering
	UObject* RainRendering(const UWorld& Owner)
	{
		UClass* Class = FindObject<UClass>(nullptr, WinterGame::RainRenderingClass);
		return Class && Class->IsChildOf(UWorldSubsystem::StaticClass()) ? Owner.GetSubsystemBase(Class) : nullptr;
	}

	bool ReadRain(UObject& Rain, float& OutIntensity)
	{
		UFunction* Function = Rain.FindFunction(FName(WinterGame::RainIntensityFunction));
		if (!Function || Function->ParmsSize != sizeof(float))
		{
			return false;
		}
		Rain.ProcessEvent(Function, &OutIntensity);
		return true;
	}

	bool WriteRain(UObject& Rain, UWorld& Owner, const float Intensity)
	{
		UFunction* Function = Rain.FindFunction(FName(WinterGame::SetRainIntensityFunction));
		if (!Function)
		{
			return false;
		}
		FStructOnScope Arguments(Function);
		FObjectPropertyBase* Context = nullptr;
		FFloatProperty* Value = nullptr;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			Context = Context ? Context : CastField<FObjectPropertyBase>(*It);
			Value = Value ? Value : CastField<FFloatProperty>(*It);
		}
		if (!Context || !Value)
		{
			return false;
		}
		Context->SetObjectPropertyValue_InContainer(Arguments.GetStructMemory(), &Owner);
		Value->SetPropertyValue_InContainer(Arguments.GetStructMemory(), Intensity);
		Rain.ProcessEvent(Function, Arguments.GetStructMemory());
		return true;
	}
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
	bFillDue = false;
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
	if (!Shapes.IsBusy())
	{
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
		FillRoofMap(*Owner);
	}
	UpdateWideMap(*Owner, Where, WideRange);
	return true;
}

//fake a little rain to update the game's map
void FWinterRainMap::FillRoofMap(UWorld& Owner)
{
	URainOcclusionWorldSubsystem* Occlusion = Owner.GetSubsystem<URainOcclusionWorldSubsystem>();
	UObject* Rain = RainRendering(Owner);
	float Intensity = 0.0f;
	if (!Occlusion || !Rain || !ReadRain(*Rain, Intensity))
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

	//it rains: the game does it itself
	if (Intensity > 0.01f)
	{
		bFillDue = false;
		return;
	}

	if (!WinterTakeFrame())
	{
		return;
	}
	bFillDue = false;
	if (WriteRain(*Rain, Owner, FillIntensity))
	{
		//private there, public in base
		static_cast<FTickableGameObject*>(Occlusion)->Tick(0.0f);
		WriteRain(*Rain, Owner, Intensity);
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

	const FFloatProperty* Cell = FindFProperty<FFloatProperty>(Manager->GetClass(), FName(WinterGame::TerrainCellProperty));
	const FFloatProperty* Over = FindFProperty<FFloatProperty>(Manager->GetClass(), FName(WinterGame::TerrainOverProperty));
	const FObjectProperty* Empty = FindFProperty<FObjectProperty>(Manager->GetClass(), FName(WinterGame::TerrainEmptyProperty));
	UFunction* Lookup = Manager->FindFunction(FName(WinterGame::TerrainLookupFunction));
	if (!Cell || !Over || !Lookup)
	{
		return false;
	}

	FStructOnScope Arguments(Lookup);
	uint8* Memory = Arguments.GetStructMemory();
	const FStructProperty* From = FindFProperty<FStructProperty>(Lookup, TEXT("WorldPosition"));
	const FStructProperty* Centre = FindFProperty<FStructProperty>(Lookup, TEXT("GridCellWPLocation"));
	const FObjectProperty* Result = CastField<FObjectProperty>(Lookup->GetReturnProperty());
	if (!From || !Centre || !Result || From->GetElementSize() != sizeof(FVector) || Centre->GetElementSize() != sizeof(FVector))
	{
		return false;
	}
	*From->ContainerPtrToValuePtr<FVector>(Memory) = Where;
	Manager->ProcessEvent(Lookup, Memory);

	OutEmpty = Empty ? Cast<UTexture2D>(Empty->GetObjectPropertyValue_InContainer(Manager)) : nullptr;
	OutTile = Cast<UTexture2D>(Result->GetObjectPropertyValue_InContainer(Memory));
	//the black tile stands for "nothing here"
	if (!OutTile || OutTile == OutEmpty)
	{
		return false;
	}
	const FVector Found = *Centre->ContainerPtrToValuePtr<FVector>(Memory);
	OutCentre = FVector2D(Found.X, Found.Y);
	OutCell = Cell->GetPropertyValue_InContainer(Manager);
	OutSpan = OutCell + Over->GetPropertyValue_InContainer(Manager);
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
	if (!WinterTakeFrame())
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
	bWideStale |= Shapes.Step(*Owner);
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

	Instance->SetVectorParameterValue(RoofCentreParameter, Centre);
	Instance->SetVectorParameterValue(RoofAxesParameter, Axes);
	Instance->SetVectorParameterValue(TerrainParameter, Terrain);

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

	Instance->SetVectorParameterValue(WideCentreParameter, Wide);
	Instance->SetVectorParameterValue(GridParameter, Grid);
	Instance->SetScalarParameterValue(TerrainZParameter, WinterGame::TerrainCaptureZ);
}
