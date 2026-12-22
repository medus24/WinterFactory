#include "WinterBuildings.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableFactoryBuilding.h"
#include "Buildables/FGBuildableFoundation.h"
#include "Buildables/FGBuildablePipeBase.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Buildables/FGBuildablePixelSign.h"
#include "Buildables/FGBuildableSignBase.h"
#include "Components/MeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Buildables/FGBuildablePoleBase.h"
#include "Buildables/FGBuildableRailroadSignal.h"
#include "Buildables/FGBuildableRailroadSwitchControl.h"
#include "Buildables/FGBuildableRailroadTrack.h"
#include "FGConveyorChainActor.h"
#include "FGConveyorItemSubSystem.h"
#include "FGItemPickup.h"
#include "FGVehicle.h"
#include "AbstractInstanceManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "InstanceData.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Materials/MaterialInterface.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "FGOutlineComponent.h"
#include "Patching/NativeHookManager.h"
#include "WinterCore.h"

//ficsmas tree detection
namespace
{
	bool IsFicsmasTree(const UClass* Class)
	{
		static const FName TreeNames[] = { FName(TEXT("Build_XmassTree_C")), FName(TEXT("FCS_Build_PlainFicsmasTree_C")) };
		for (const UClass* C = Class; C; C = C->GetSuperClass())
		{
			for (const FName& Name : TreeNames)
			{
				if (C->GetFName() == Name)
				{
					return true;
				}
			}
		}
		return false;
	}
}

//edible plants (berry, nut, mushroom)
namespace
{
	bool IsEdiblePlant(const UClass* Class)
	{
		static const FName EdibleName(TEXT("BP_Edible_C"));
		for (const UClass* C = Class; C; C = C->GetSuperClass())
		{
			if (C->GetFName() == EdibleName)
			{
				return true;
			}
		}
		return false;
	}
}

//group assignment
EWinterGroup FWinterMarkRules::GetGroup(const UClass* ActorClass)
{
	if (!ActorClass)
	{
		return EWinterGroup::None;
	}

	//ficsmas tree
	if (IsFicsmasTree(ActorClass))
	{
		return EWinterGroup::FicsmasTree;
	}

	//edible plant
	if (IsEdiblePlant(ActorClass))
	{
		return EWinterGroup::None;
	}

	//vehicle
	if (ActorClass->IsChildOf(AFGVehicle::StaticClass()))
	{
		return EWinterGroup::Vehicle;
	}

	//item
	if (ActorClass->IsChildOf(AFGItemPickup::StaticClass()) || IsComponentOwner(ActorClass))
	{
		return EWinterGroup::Item;
	}

	//buildable
	if (ActorClass->IsChildOf(AFGBuildable::StaticClass()))
	{
		//foundation
		if (ActorClass->IsChildOf(AFGBuildableFoundation::StaticClass()))
		{
			return EWinterGroup::Foundation;
		}

		//sign
		if (ActorClass->IsChildOf(AFGBuildableSignBase::StaticClass()))
		{
			return EWinterGroup::Sign;
		}

		//random (pipes, stairs, etc.)
		if (ActorClass->IsChildOf(AFGBuildableFactoryBuilding::StaticClass())
			|| ActorClass->IsChildOf(AFGBuildablePipeBase::StaticClass())
			|| ActorClass->IsChildOf(AFGBuildablePoleBase::StaticClass()))
		{
			return EWinterGroup::Structural;
		}

		//rails
		if (ActorClass->IsChildOf(AFGBuildableRailroadTrack::StaticClass())
			|| ActorClass->IsChildOf(AFGBuildableRailroadSignal::StaticClass())
			|| ActorClass->IsChildOf(AFGBuildableRailroadSwitchControl::StaticClass()))
		{
			return EWinterGroup::Rail;
		}

		//production
		if (ActorClass->IsChildOf(AFGBuildableManufacturer::StaticClass()))
		{
			return EWinterGroup::Production;
		}

		//other
		return EWinterGroup::OtherBuilding;
	}

	return EWinterGroup::None;
}

//read group snow state
EWinterMark FWinterMarkRules::GetMark(const EWinterGroup Group, const FWinterSettings& Settings)
{
	const auto Snowy = [](const bool bSnow) { return bSnow ? EWinterMark::None : EWinterMark::Vanilla; };
	switch (Group)
	{
	case EWinterGroup::Structural:   return Snowy(Settings.bStructureSnow);
	case EWinterGroup::Sign:         return Snowy(Settings.bSignSnow);
	case EWinterGroup::FicsmasTree:  return Snowy(Settings.bTreeSnow);
	case EWinterGroup::Foundation:   return Snowy(Settings.bFoundationSnow);
	case EWinterGroup::Rail:         return Snowy(Settings.bRailSnow);
	case EWinterGroup::Production:   return Snowy(Settings.bProductionSnow);
	case EWinterGroup::OtherBuilding:return Snowy(Settings.bOtherSnow);
	case EWinterGroup::Vehicle:      return Settings.bIcedVehicles ? EWinterMark::Vehicle : EWinterMark::Vanilla;
	case EWinterGroup::Item:         return Snowy(Settings.bFrozenItems);
	default:                         return EWinterMark::None;
	}
}

//exclude screens
bool FWinterMarkRules::IsSignScreen(const AActor* Owner, const UMeshComponent* Mesh)
{
	if (!Owner || !Mesh)
	{
		return false;
	}

	if (Owner->IsA(AFGBuildablePixelSign::StaticClass()))
	{
		return true;
	}

	if (const UStaticMeshComponent* StaticMesh = Cast<UStaticMeshComponent>(Mesh))
	{
		const UStaticMesh* Asset = StaticMesh->GetStaticMesh();
		return Asset && Asset->GetPathName().StartsWith(TEXT("/Engine/BasicShapes/"));
	}
	return false;
}

//exclude conveyors
bool FWinterMarkRules::IsComponentOwner(const UClass* ActorClass)
{
	return ActorClass
		&& (ActorClass->IsChildOf(AFGConveyorChainActor::StaticClass()) || ActorClass->IsChildOf(AFGConveyorItemSubsystem::StaticClass()));
}

//object flags
namespace
{

	//marks a vehicle, the shader tests the same value
	constexpr int32 VehicleBits = 64 | 128;
	constexpr int32 GameBits = 0x0F;

	//a sweep over many frames
	constexpr double SweepBudget = 0.001;

	const TCHAR* const HighlightCollectionPath = WinterGame::ModCollection;
	const FName HighlightParameterName(TEXT("HighlightMark"));

	//markers the hooks talk to
	TArray<FWinterStencilMarker*>& RunningMarkers()
	{
		static TArray<FWinterStencilMarker*> List;
		return List;
	}

	//find meshes inside any property
	void CollectStaticMeshes(const FProperty* Property, const void* Value, const TFunctionRef<void(const UStaticMesh*)>& Visit, const int32 Depth = 0)
	{
		if (!Property || !Value || Depth > 4)
		{
			return;
		}

		if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
		{
			if (ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf(UStaticMesh::StaticClass()))
			{
				if (const UStaticMesh* Mesh = Cast<UStaticMesh>(ObjectProperty->GetObjectPropertyValue(Value)))
				{
					Visit(Mesh);
				}
			}
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			for (TFieldIterator<FProperty> It(StructProperty->Struct); It; ++It)
			{
				CollectStaticMeshes(*It, It->ContainerPtrToValuePtr<void>(Value), Visit, Depth + 1);
			}
		}
		else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			FScriptArrayHelper Array(ArrayProperty, Value);
			const int32 Count = FMath::Min(Array.Num(), 64);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				CollectStaticMeshes(ArrayProperty->Inner, Array.GetRawPtr(Index), Visit, Depth + 1);
			}
		}
	}
}

//world check
bool FWinterStencilMarker::IsRunning() const
{
	return World.IsValid() && !bPaused;
}

//start mod
void FWinterStencilMarker::Start(UWorld& InWorld, const FWinterSettings& Settings)
{
	if (IsRunning())
	{
		Apply(Settings);
		return;
	}

	//back from a pause the other marks are still on
	const bool bResume = bPaused;
	bPaused = false;
	World = &InWorld;
	Current = Settings;
	if (!bResume)
	{
		EnsureCustomDepth();
	}
	Bind(InWorld);

	SweepWorld(false);
}

void FWinterStencilMarker::Bind(UWorld& InWorld)
{
	RunningMarkers().AddUnique(this);
	SpawnHandle = InWorld.AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateRaw(this, &FWinterStencilMarker::OnActorSpawned));
}

void FWinterStencilMarker::Pause(const FWinterSettings& Settings)
{
	if (!IsRunning())
	{
		return;
	}
	Unbind();
	Pending.Reset();
	Retry.Reset();
	//drawn twice
	RemoveGlass();
	Glass.Reset();
	SetHighlightMark(EWinterMark::None);
	HighlightedActor.Reset();
	Current = Settings;
	bPaused = true;
	//takes the vehicle marks off, then nothing runs
	SweepWorld(false);
}

//apply settings
void FWinterStencilMarker::Apply(const FWinterSettings& Settings)
{
	if (!IsRunning())
	{
		return;
	}

	const bool bMattersForMarks = Settings.bStructureSnow != Current.bStructureSnow
		|| Settings.bSignSnow != Current.bSignSnow
		|| Settings.bTreeSnow != Current.bTreeSnow
		|| Settings.bFoundationSnow != Current.bFoundationSnow
		|| Settings.bRailSnow != Current.bRailSnow
		|| Settings.bProductionSnow != Current.bProductionSnow
		|| Settings.bOtherSnow != Current.bOtherSnow
		|| Settings.bFrozenItems != Current.bFrozenItems
		|| Settings.bFlatSnow != Current.bFlatSnow
		|| Settings.bIcedVehicles != Current.bIcedVehicles;
	Current = Settings;

	if (bMattersForMarks)
	{
		StopVehicleWatch();
		SweepWorld(false);
	}
}

//stop mod
void FWinterStencilMarker::Stop()
{
	if (!World.IsValid())
	{
		return;
	}

	Unbind();
	SetHighlightMark(EWinterMark::None);
	RemoveGlass();
	//also from a pause: clear everything
	bPaused = false;
	SweepWorld(true);

	//return flags to default
	for (const TWeakObjectPtr<UMeshComponent>& Weak : DecalsOff)
	{
		if (UMeshComponent* Component = Weak.Get())
		{
			Component->SetReceivesDecals(true);
		}
	}
	RestoreCustomDepth();
	ResetState();

}

//shutdown mod
void FWinterStencilMarker::Shutdown()
{
	if (!World.IsValid())
	{
		return;
	}

	Unbind();
	SetHighlightMark(EWinterMark::None);
	RestoreCustomDepth();
	ResetState();
}

//remove handles
void FWinterStencilMarker::Unbind()
{
	RunningMarkers().Remove(this);

	if (SpawnHandle.IsValid())
	{
		if (UWorld* Owner = World.Get())
		{
			Owner->RemoveOnActorSpawnedHandler(SpawnHandle);
		}
		SpawnHandle.Reset();
	}

	if (PendingTicker.IsValid())
	{
		FTSTicker::RemoveTicker(PendingTicker);
		PendingTicker.Reset();
	}

	StopVehicleWatch();
}

void FWinterStencilMarker::StopVehicleWatch()
{
	if (VehiclePostTickHandle.IsValid())
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(VehiclePostTickHandle);
		VehiclePostTickHandle.Reset();
	}
	Vehicles.Reset();
	bVehicleLit = false;
}

//forget everything
void FWinterStencilMarker::ResetState()
{
	World.Reset();
	bPaused = false;
	Collection.Reset();
	HighlightedActor.Reset();
	Vehicles.Reset();
	bVehicleLit = false;
	Pending.Reset();
	Retry.Reset();
	Unswept.Reset();
	ComponentOwners.Reset();
	DecalsOff.Empty();
	PlainItems.Empty();
	Glazed.Empty();
	Glass.Reset();
	GlassMaterials.Empty();
	RefreshCount = 0;
	InstanceManager.Reset();
	InstanceManagerSeen = -1;
	NextVisual = INDEX_NONE;
	ClassInfos.Reset();
	GroupOfMesh.Reset();
	UnmappedMeshes.Empty();
	bMeshGroupsFresh = false;
	ScannedClasses = -1;
}

//group of a class (cached)
FWinterStencilMarker::FClassInfo FWinterStencilMarker::GetClassInfo(UClass* Class)
{
	if (const FClassInfo* Found = ClassInfos.Find(Class))
	{
		return *Found;
	}

	FClassInfo Info;
	if (Class->IsChildOf(AAbstractInstanceManager::StaticClass()))
	{
		Info.Kind = EOwnerKind::InstanceManager;
	}
	else
	{
		Info.Group = FWinterMarkRules::GetGroup(Class);
		if (FWinterMarkRules::IsComponentOwner(Class))
		{
			Info.Kind = EOwnerKind::ComponentOwner;
		}
	}

	ClassInfos.Add(Class, Info);
	return Info;
}

//group of a lightweight mesh
EWinterGroup FWinterStencilMarker::GetGroupOfMesh(const UStaticMesh* Mesh)
{
	if (!Mesh)
	{
		return EWinterGroup::OtherBuilding;
	}

	if (const EWinterGroup* Found = GroupOfMesh.Find(Mesh))
	{
		return *Found;
	}

	//rebuild if new classes were loaded
	if (!bMeshGroupsFresh)
	{
		bMeshGroupsFresh = true;

		TArray<UClass*> BuildableClasses;
		GetDerivedClasses(AFGBuildable::StaticClass(), BuildableClasses, true);
		if (BuildableClasses.Num() != ScannedClasses)
		{
			ScannedClasses = BuildableClasses.Num();
			UnmappedMeshes.Empty();
			RebuildMeshGroups(BuildableClasses);

			if (const EWinterGroup* Found = GroupOfMesh.Find(Mesh))
			{
				return *Found;
			}
		}
	}

	if (UnmappedMeshes.Contains(Mesh))
	{
		return EWinterGroup::OtherBuilding;
	}

	UnmappedMeshes.Add(Mesh);
	return EWinterGroup::OtherBuilding;
}

//mesh -> group
void FWinterStencilMarker::RebuildMeshGroups(const TArray<UClass*>& BuildableClasses)
{
	GroupOfMesh.Reset();

	//lightweight data first
	for (UClass* BuildableClass : BuildableClasses)
	{
		if (BuildableClass->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists | CLASS_Deprecated))
		{
			continue;
		}

		const AFGBuildable* Defaults = Cast<AFGBuildable>(BuildableClass->GetDefaultObject(false));
		const UAbstractInstanceDataObject* InstanceData = Defaults ? Defaults->GetLightweightInstanceData() : nullptr;
		if (!InstanceData)
		{
			continue;
		}

		const EWinterGroup Group = GetClassInfo(BuildableClass).Group;
		for (const FInstanceData& Instance : InstanceData->GetInstanceData())
		{
			if (Instance.StaticMesh)
			{
				GroupOfMesh.Add(Instance.StaticMesh, Group);
			}
		}
	}

	//then every mesh the class refers to
	for (UClass* BuildableClass : BuildableClasses)
	{
		if (BuildableClass->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists | CLASS_Deprecated))
		{
			continue;
		}

		const UObject* Defaults = BuildableClass->GetDefaultObject(false);
		if (!Defaults)
		{
			continue;
		}

		const EWinterGroup Group = GetClassInfo(BuildableClass).Group;
		const auto Claim = [&](const UStaticMesh* Mesh)
		{
			if (!GroupOfMesh.Contains(Mesh))
			{
				GroupOfMesh.Add(Mesh, Group);
			}
		};
		for (TFieldIterator<FProperty> PropertyIt(BuildableClass); PropertyIt; ++PropertyIt)
		{
			CollectStaticMeshes(*PropertyIt, PropertyIt->ContainerPtrToValuePtr<void>(Defaults), Claim);
		}
	}
}

//used by clear patterns
bool FWinterStencilMarker::GetsSnow(const UStaticMesh* Mesh)
{
	return IsRunning() && FWinterMarkRules::GetMark(GetGroupOfMesh(Mesh), Current) == EWinterMark::None;
}

//custom depth with stencil on
void FWinterStencilMarker::EnsureCustomDepth()
{
	IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
	if (!Variable)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("r.CustomDepth not found"));
		return;
	}

	if (Variable->GetInt() == 3)
	{
		return;
	}

	SavedCustomDepth = Variable->GetInt();
	Variable->Set(3, ECVF_SetByConsole);
}

//return to default
void FWinterStencilMarker::RestoreCustomDepth()
{
	if (SavedCustomDepth < 0)
	{
		return;
	}

	if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth")))
	{
		Variable->Set(SavedCustomDepth, ECVF_SetByConsole);
	}
	SavedCustomDepth = -1;
}

//apply mark to mesh
void FWinterStencilMarker::ApplyMark(UMeshComponent* Component, const EWinterMark Mark)
{
	if (!Component)
	{
		return;
	}

	//return to default
	if (Mark == EWinterMark::Vanilla)
	{
		if (Component->bReceivesDecals)
		{
			Component->SetReceivesDecals(false);
			DecalsOff.Add(Component);
			++Changes;
		}
	}
	else if (DecalsOff.Remove(Component) > 0)
	{
		Component->SetReceivesDecals(true);
		++Changes;
	}

	const bool bDrawn = Component->bRenderCustomDepth;
	const int32 Value = Component->CustomDepthStencilValue;

	//bits unavailable check
	if (bDrawn && (Value & ~(VehicleBits | GameBits)) != 0)
	{
		return;
	}

	//vehicle bits + game outline bits
	const bool bVehicle = Mark == EWinterMark::Vehicle && !bPaused;
	const int32 GameValue = bDrawn ? (Value & GameBits) : 0;
	const int32 Wanted = (bVehicle ? VehicleBits : 0) | GameValue;
	const bool bWantDrawn = bVehicle || GameValue != 0;

	if (!bWantDrawn)
	{
		if (bDrawn)
		{
			Component->SetRenderCustomDepth(false);
			Component->SetCustomDepthStencilValue(0);
			++Changes;
		}
		return;
	}

	if (bDrawn && Value == Wanted)
	{
		return;
	}

	Component->SetCustomDepthStencilValue(Wanted);
	Component->SetRenderCustomDepth(true);
	++Changes;
}

void FWinterStencilMarker::SetPlain(UMeshComponent* Component, const bool bPlain)
{
	if (!Component)
	{
		return;
	}
	if (bPlain)
	{
		if (Component->bCastContactShadow)
		{
			PlainItems.Add(Component, true);
			Component->SetCastContactShadow(false);
			++Changes;
		}
		return;
	}
	if (PlainItems.Remove(Component) > 0)
	{
		Component->SetCastContactShadow(true);
		++Changes;
	}
}

//the game tags its glass, and only see-through ones miss the decal
bool FWinterStencilMarker::IsGlass(const UMaterialInterface* Material)
{
	if (const bool* Known = GlassMaterials.Find(Material))
	{
		return *Known;
	}
	static const FName GlassSurface(TEXT("PhysMat_Glass"));
	const UPhysicalMaterial* Surface = Material->GetPhysicalMaterial();
	const bool bGlass = IsTranslucentBlendMode(*Material) && Surface && Surface->GetFName() == GlassSurface;
	GlassMaterials.Add(Material, bGlass);
	return bGlass;
}

void FWinterStencilMarker::ApplyGlass(UMeshComponent* Component)
{
	UMaterialInterface* Layer = Glass.Get();
	if (!Layer || !Component || !Component->IsA<UStaticMeshComponent>())
	{
		return;
	}

	uint64 Slots = 0;
	const int32 Count = FMath::Min(Component->GetNumMaterials(), 64);
	for (int32 Slot = 0; Slot < Count; ++Slot)
	{
		const UMaterialInterface* Material = Component->GetMaterial(Slot);
		if (!Material || !IsGlass(Material))
		{
			continue;
		}
		if (Component->MaterialSlotsOverlayMaterial.Num() <= Slot)
		{
			Component->MaterialSlotsOverlayMaterial.SetNum(Slot + 1);
		}
		//someone else's layer stays
		if (!Component->MaterialSlotsOverlayMaterial[Slot])
		{
			Component->MaterialSlotsOverlayMaterial[Slot] = Layer;
			Slots |= 1ull << Slot;
		}
	}

	if (Slots != 0)
	{
		Glazed.FindOrAdd(Component) |= Slots;
		Component->MarkRenderStateDirty();
		++Changes;
	}
}

void FWinterStencilMarker::RemoveGlass()
{
	for (const TPair<TWeakObjectPtr<UMeshComponent>, uint64>& Pair : Glazed)
	{
		UMeshComponent* Component = Pair.Key.Get();
		if (!Component)
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Component->MaterialSlotsOverlayMaterial.Num(); ++Slot)
		{
			if (Pair.Value & (1ull << Slot))
			{
				Component->MaterialSlotsOverlayMaterial[Slot] = nullptr;
			}
		}
		Component->MarkRenderStateDirty();
	}
	Glazed.Empty();
}

void FWinterStencilMarker::SetGlass(UMaterialInterface* Material)
{
	if (!IsRunning() || Glass.Get() == Material)
	{
		return;
	}
	RemoveGlass();
	Glass = Material;
	if (Material)
	{
		SweepWorld(false);
	}
}

//mark every mesh of an actor
bool FWinterStencilMarker::ApplyToActor(AActor* Actor, const FClassInfo& Info, const bool bClear)
{
	TInlineComponentArray<UMeshComponent*> Meshes;
	Actor->GetComponents(Meshes);
	if (Meshes.IsEmpty())
	{
		return false;
	}

	//clear mark
	const EWinterMark Mark = bClear ? EWinterMark::None : FWinterMarkRules::GetMark(Info.Group, Current);
	for (UMeshComponent* Mesh : Meshes)
	{
		const bool bScreen = !bClear && Info.Group == EWinterGroup::Sign && FWinterMarkRules::IsSignScreen(Actor, Mesh);
		ApplyMark(Mesh, bScreen ? EWinterMark::Vanilla : Mark);
		if (!bClear && Info.Group != EWinterGroup::Item && Info.Group != EWinterGroup::Vehicle)
		{
			ApplyGlass(Mesh);
		}
		if (Info.Group == EWinterGroup::Item)
		{
			SetPlain(Mesh, !bClear && !bPaused && Current.bFlatSnow && Mark == EWinterMark::None);
		}
	}

	if (!bClear)
	{
		//vehicle mark
		if (Mark == EWinterMark::Vehicle && !bPaused)
		{
			TrackVehicle(Actor);
		}
	}
	return true;
}

//lightweight buildables
bool FWinterStencilMarker::ApplyToInstanceManager(const bool bClear)
{
	AActor* Manager = InstanceManager.Get();
	if (!Manager)
	{
		return false;
	}

	//again from the start when components were added
	const int32 Count = Manager->GetComponents().Num();
	if (bClear || Count != InstanceManagerSeen)
	{
		InstanceManagerSeen = Count;
		NextVisual = 0;
	}
	if (NextVisual == INDEX_NONE)
	{
		return false;
	}

	TInlineComponentArray<ULightweightHierarchicalInstancedStaticMeshComponent*> Visuals;
	Manager->GetComponents(Visuals);

	for (; NextVisual < Visuals.Num(); ++NextVisual)
	{
		//clearing is done at once
		if (!bClear && !WinterAskFrame(EWinterWork::Marks, WinterShare::LightweightMark))
		{
			return true;
		}
		ULightweightHierarchicalInstancedStaticMeshComponent* Visual = Visuals[NextVisual];
		const EWinterGroup Group = GetGroupOfMesh(Visual->GetStaticMesh());
		const int32 Before = Changes;
		ApplyMark(Visual, bClear ? EWinterMark::None : FWinterMarkRules::GetMark(Group, Current));
		if (!bClear)
		{
			ApplyGlass(Visual);
		}
		WinterUseFrame((Changes - Before) * WinterShare::LightweightMark);
	}
	NextVisual = INDEX_NONE;
	return false;
}

//every actor in the world
void FWinterStencilMarker::SweepWorld(const bool bClear)
{
	UWorld* Owner = World.Get();
	if (!Owner)
	{
		return;
	}

	bMeshGroupsFresh = false;
	InstanceManager.Reset();
	InstanceManagerSeen = -1;
	NextVisual = INDEX_NONE;
	Unswept.Reset();
	if (!bClear)
	{
		ComponentOwners.Reset();
	}

	for (TActorIterator<AActor> It(Owner); It; ++It)
	{
		AActor* Actor = *It;
		const FClassInfo Info = GetClassInfo(Actor->GetClass());

		if (Info.Kind == EOwnerKind::InstanceManager)
		{
			//lightweight buildings are never vehicles
			if (!bPaused)
			{
				InstanceManager = Actor;
			}
			continue;
		}
		if (Info.Group == EWinterGroup::None)
		{
			continue;
		}

		//a pause only concerns these
		if (bPaused && Info.Group != EWinterGroup::Vehicle && Info.Group != EWinterGroup::Item)
		{
			continue;
		}

		//clearing at once, marking over many frames
		if (bClear)
		{
			ApplyToActor(Actor, Info, true);
		}
		else
		{
			Unswept.Add(Actor);
		}
	}

	if (bClear)
	{
		ApplyToInstanceManager(true);
	}
	else
	{
		WakeTicker();
	}
}

bool FWinterStencilMarker::SweepStep()
{
	const double Begun = FPlatformTime::Seconds();
	while (!Unswept.IsEmpty() && FPlatformTime::Seconds() - Begun < SweepBudget && WinterAskFrame(EWinterWork::Marks, WinterShare::Mark))
	{
		AActor* Actor = Unswept.Pop(EAllowShrinking::No).Get();
		if (!Actor)
		{
			continue;
		}
		const FClassInfo Info = GetClassInfo(Actor->GetClass());
		const int32 Before = Changes;
		ApplyToActor(Actor, Info, false);
		WinterUseFrame((Changes - Before) * WinterShare::Mark);
		if (Info.Kind == EOwnerKind::ComponentOwner)
		{
			ComponentOwners.Add({ Actor, Actor->GetComponents().Num() });
		}
	}
	return !Unswept.IsEmpty();
}

void FWinterStencilMarker::WakeTicker()
{
	if (!PendingTicker.IsValid())
	{
		PendingTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FWinterStencilMarker::ProcessPending), 0.0f);
	}
}

//new actor
void FWinterStencilMarker::OnActorSpawned(AActor* Actor)
{
	if (!Actor)
	{
		return;
	}

	const FClassInfo Info = GetClassInfo(Actor->GetClass());
	if (Info.Kind == EOwnerKind::InstanceManager)
	{
		InstanceManager = Actor;
		InstanceManagerSeen = -1;
		return;
	}
	if (Info.Group == EWinterGroup::None)
	{
		return;
	}

	//add to queue
	Pending.Add(Actor);
	WakeTicker();
}

//mark new actors next frame, then the sweep
bool FWinterStencilMarker::ProcessPending(float /*DeltaTime*/)
{
	TArray<TWeakObjectPtr<AActor>> Batch = MoveTemp(Pending);
	Pending.Reset();

	for (const TWeakObjectPtr<AActor>& Weak : Batch)
	{
		AActor* Actor = Weak.Get();
		if (!Actor)
		{
			continue;
		}

		const FClassInfo Info = GetClassInfo(Actor->GetClass());
		if (!ApplyToActor(Actor, Info, false))
		{
			Retry.Add(Actor);
		}
		if (Info.Kind == EOwnerKind::ComponentOwner)
		{
			ComponentOwners.Add({ Actor, Actor->GetComponents().Num() });
		}
	}

	const bool bSweeping = SweepStep();
	const bool bInstances = ApplyToInstanceManager(false);
	const bool bMore = bSweeping || bInstances || !Pending.IsEmpty();
	if (!bMore)
	{
		PendingTicker.Reset();
	}
	return bMore;
}

//called by the outline hooks
void FWinterStencilMarker::NotifyOutlineChanged(AActor* Actor, UMeshComponent* OnlyComponent, const bool bShown)
{
	if (!Actor)
	{
		return;
	}

	UWorld* ActorWorld = Actor->GetWorld();
	for (FWinterStencilMarker* Marker : RunningMarkers())
	{
		if (Marker->World.Get() == ActorWorld)
		{
			Marker->ReapplyForOutline(Actor, OnlyComponent, bShown);
		}
	}
}

//vehicle mark vs highlight
void FWinterStencilMarker::ReapplyForOutline(AActor* Actor, UMeshComponent* OnlyComponent, const bool bShown)
{
	const FClassInfo Info = GetClassInfo(Actor->GetClass());
	const bool bVehicle = Info.Group != EWinterGroup::None && FWinterMarkRules::GetMark(Info.Group, Current) == EWinterMark::Vehicle;

	if (bShown)
	{
		if (bVehicle)
		{
			HighlightedActor = Actor;
			SetHighlightMark(EWinterMark::Vehicle);
		}
		return;
	}

	//highlight removed
	if (!HighlightedActor.IsValid() || HighlightedActor.Get() == Actor)
	{
		HighlightedActor.Reset();
		SetHighlightMark(EWinterMark::None);
	}

	//put the mark back
	if (!bVehicle)
	{
		return;
	}
	if (OnlyComponent)
	{
		ApplyMark(OnlyComponent, EWinterMark::Vehicle);
		return;
	}
	ApplyToActor(Actor, Info, false);
}

//highlighted vehicle
void FWinterStencilMarker::SetHighlightMark(const EWinterMark Mark)
{
	UWorld* Owner = World.Get();
	if (!Owner)
	{
		return;
	}

	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, HighlightCollectionPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("Material parameter collection '%s' could not be loaded: a highlighted building will not stay free of snow"), HighlightCollectionPath);
			return;
		}
		Collection = Asset;
	}

	const float Value = Mark == EWinterMark::Vehicle ? 1.0f : 0.0f;
	if (UMaterialParameterCollectionInstance* Instance = Owner->GetParameterCollectionInstance(Asset))
	{
		Instance->SetScalarParameterValue(HighlightParameterName, Value);
	}
}

//watch a marked vehicle
void FWinterStencilMarker::TrackVehicle(AActor* Actor)
{
	if (!Vehicles.ContainsByPredicate([Actor](const FWatchedVehicle& Watched) { return Watched.Actor.Get() == Actor; }))
	{
		Vehicles.AddDefaulted_GetRef().Actor = Actor;
	}
	if (!VehiclePostTickHandle.IsValid())
	{
		VehiclePostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWinterStencilMarker::OnPostActorTick);
	}
}

//vehicles wipe their marks, put them back
void FWinterStencilMarker::OnPostActorTick(UWorld* TickedWorld, ELevelTick /*TickType*/, const float /*DeltaSeconds*/)
{
	UWorld* Owner = World.Get();
	if (!Owner || TickedWorld != Owner || !Owner->HasBegunPlay())
	{
		return;
	}

	const EWinterMark Mark = EWinterMark::Vehicle;
	AActor* LitVehicle = nullptr;

	for (int32 Index = Vehicles.Num() - 1; Index >= 0; --Index)
	{
		FWatchedVehicle& Watched = Vehicles[Index];
		AActor* Vehicle = Watched.Actor.Get();
		if (!Vehicle)
		{
			Vehicles.RemoveAtSwap(Index);
			continue;
		}

		//list meshes again if changed
		const int32 Components = Vehicle->GetComponents().Num();
		if (Components != Watched.SeenComponents)
		{
			Watched.SeenComponents = Components;
			TInlineComponentArray<UMeshComponent*> Found;
			Vehicle->GetComponents(Found);
			Watched.Meshes.Reset(Found.Num());
			for (UMeshComponent* Mesh : Found)
			{
				Watched.Meshes.Add(Mesh);
			}
		}

		for (const TWeakObjectPtr<UMeshComponent>& Weak : Watched.Meshes)
		{
			UMeshComponent* Mesh = Weak.Get();
			if (!Mesh)
			{
				Watched.SeenComponents = -1;
				continue;
			}
			if (Mesh->bRenderCustomDepth && Mesh->CustomDepthStencilValue == VehicleBits)
			{
				continue;
			}
			if (Mesh->bRenderCustomDepth && (Mesh->CustomDepthStencilValue & GameBits) != 0)
			{
				LitVehicle = Vehicle;
				continue;
			}
			ApplyMark(Mesh, Mark);
		}
	}

	//vehicle highlight
	if (LitVehicle)
	{
		if (HighlightedActor.Get() != LitVehicle)
		{
			HighlightedActor = LitVehicle;
			SetHighlightMark(Mark);
		}
		bVehicleLit = true;
	}
	else if (bVehicleLit)
	{
		bVehicleLit = false;
		if (!HighlightedActor.IsValid() || Vehicles.ContainsByPredicate([this](const FWatchedVehicle& Watched) { return Watched.Actor == HighlightedActor; }))
		{
			HighlightedActor.Reset();
			SetHighlightMark(EWinterMark::None);
		}
	}
}

//periodic refresh
void FWinterStencilMarker::Refresh()
{
	if (!IsRunning())
	{
		return;
	}

	bMeshGroupsFresh = false;

	++RefreshCount;

	//clean up once a minute
	if (RefreshCount % 240 == 0)
	{
		for (auto It = ClassInfos.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
		for (auto It = DecalsOff.CreateIterator(); It; ++It)
		{
			if (!It->IsValid())
			{
				It.RemoveCurrent();
			}
		}
		for (auto It = Glazed.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
		GlassMaterials.Empty();
		for (auto It = PlainItems.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
	}

	//actors that had no mesh yet
	if (!Retry.IsEmpty())
	{
		TArray<TWeakObjectPtr<AActor>> Batch = MoveTemp(Retry);
		Retry.Reset();
		for (const TWeakObjectPtr<AActor>& Weak : Batch)
		{
			if (AActor* Actor = Weak.Get())
			{
				ApplyToActor(Actor, GetClassInfo(Actor->GetClass()), false);
			}
		}
	}

	if (ApplyToInstanceManager(false))
	{
		WakeTicker();
	}

	//new conveyor items
	for (int32 Index = ComponentOwners.Num() - 1; Index >= 0; --Index)
	{
		AActor* Actor = ComponentOwners[Index].Actor.Get();
		if (!Actor)
		{
			ComponentOwners.RemoveAtSwap(Index);
			continue;
		}

		const int32 Count = Actor->GetComponents().Num();
		if (Count != ComponentOwners[Index].SeenComponents)
		{
			ComponentOwners[Index].SeenComponents = Count;
			ApplyToActor(Actor, GetClassInfo(Actor->GetClass()), false);
		}
	}
}

//outline hooks
namespace
{
	bool bInstalled = false;

	FDelegateHandle ShowHandle;
	FDelegateHandle ShowComponentHandle;
	FDelegateHandle HideHandle;
	FDelegateHandle HideComponentHandle;
}

void WinterOutlineHooks::Install()
{
#if !WITH_EDITOR
	if (bInstalled || IsRunningDedicatedServer())
	{
		return;
	}
	bInstalled = true;

	ShowHandle = SUBSCRIBE_METHOD_AFTER(UFGOutlineComponent::ShowOutline,
		[](UFGOutlineComponent* /*Self*/, AActor* Actor, EOutlineColor /*Color*/, bool /*bCreateDefaultProxies*/, bool /*bOnlyHighlightProxies*/)
		{
			FWinterStencilMarker::NotifyOutlineChanged(Actor, nullptr, true);
		});

	ShowComponentHandle = SUBSCRIBE_METHOD_AFTER(UFGOutlineComponent::ShowOutlineForStaticMeshComponent,
		[](UFGOutlineComponent* /*Self*/, AActor* Actor, UStaticMeshComponent* Component, EOutlineColor /*Color*/)
		{
			FWinterStencilMarker::NotifyOutlineChanged(Actor, Component, true);
		});

	HideHandle = SUBSCRIBE_METHOD_AFTER(UFGOutlineComponent::HideOutline,
		[](UFGOutlineComponent* /*Self*/, AActor* Actor)
		{
			FWinterStencilMarker::NotifyOutlineChanged(Actor, nullptr, false);
		});

	HideComponentHandle = SUBSCRIBE_METHOD_AFTER(UFGOutlineComponent::HideOutlineForStaticMeshComponent,
		[](UFGOutlineComponent* /*Self*/, AActor* Actor, UStaticMeshComponent* Component)
		{
			FWinterStencilMarker::NotifyOutlineChanged(Actor, Component, false);
		});

#endif
}

void WinterOutlineHooks::Remove()
{
#if !WITH_EDITOR
	if (!bInstalled)
	{
		return;
	}
	bInstalled = false;

	UNSUBSCRIBE_METHOD(UFGOutlineComponent::ShowOutline, ShowHandle);
	UNSUBSCRIBE_METHOD(UFGOutlineComponent::ShowOutlineForStaticMeshComponent, ShowComponentHandle);
	UNSUBSCRIBE_METHOD(UFGOutlineComponent::HideOutline, HideHandle);
	UNSUBSCRIBE_METHOD(UFGOutlineComponent::HideOutlineForStaticMeshComponent, HideComponentHandle);
#endif
}
