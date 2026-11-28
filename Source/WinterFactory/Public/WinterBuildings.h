#pragma once

#include "CoreMinimal.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "WinterSettings.h"

class AActor;
class UClass;
class UMeshComponent;
class UMaterialParameterCollection;
class UStaticMesh;
class UWorld;

//groups
enum class EWinterGroup : uint8
{
	None,           //foliage, terrain, etc.
	Structural,     //beams, pillars, walls, stairs, walkways, pipes, poles
	Foundation,     //foundations + ramps
	Sign,           //signs (body)
	Rail,           //rails
	Production,     //production
	OtherBuilding,  //extractors, power, belts, wires, signs, stations, etc.
	FicsmasTree,    //ficsmas trees
	Vehicle,		//vehicles
	Item,           //items
};

//snow type
enum class EWinterMark : uint8
{
	None,     //normal snow
	Vanilla,  //no snow
	Frost,    //frost
};

//what gets snow
struct WINTERFACTORY_API FWinterMarkRules
{
	static EWinterGroup GetGroup(const UClass* ActorClass);

	static EWinterMark GetMark(EWinterGroup Group, const FWinterSettings& Settings);

	static bool IsSignScreen(const AActor* Owner, const UMeshComponent* Mesh);

	static bool IsComponentOwner(const UClass* ActorClass);
};

//markers
class WINTERFACTORY_API FWinterStencilMarker
{
public:
	//active check
	bool IsRunning() const;

	//start
	void Start(UWorld& World, const FWinterSettings& Settings);
	void Stop();
	void Shutdown();

	void Apply(const FWinterSettings& Settings);

	void Refresh();

	bool GetsSnow(const UStaticMesh* Mesh);

	static void NotifyOutlineChanged(AActor* Actor, UMeshComponent* OnlyComponent, bool bShown);

private:
	enum class EOwnerKind : uint8
	{
		Plain,           //mesh right after spawn
		ComponentOwner,  //mesh changes
		InstanceManager, //lightweight buildables
	};

	struct FClassInfo
	{
		EWinterGroup Group = EWinterGroup::None;
		EOwnerKind Kind = EOwnerKind::Plain;
	};

	struct FComponentOwner
	{
		TWeakObjectPtr<AActor> Actor;
		int32 SeenComponents = 0;
	};

	FClassInfo GetClassInfo(UClass* Class);

	//lightweight
	EWinterGroup GetGroupOfMesh(const UStaticMesh* Mesh);
	void RebuildMeshGroups();

	//apply mark to actor
	bool ApplyToActor(AActor* Actor, const FClassInfo& Info, bool bClear);
	//apply mart to instance manager
	void ApplyToInstanceManager(bool bClear);
	//refresh mark
	void ApplyMark(UMeshComponent* Component, EWinterMark Mark, bool bVehicle = false);

	void SweepWorld(bool bClear);

	void OnActorSpawned(AActor* Actor);
	bool ProcessPending(float DeltaTime);
	void ReapplyForOutline(AActor* Actor, UMeshComponent* OnlyComponent, bool bShown);
	void SetHighlightMark(EWinterMark Mark);

	//vehicle tracking
	void TrackVehicle(AActor* Actor);
	void StopVehicleWatch();

	//periodic refresh
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	void EnsureCustomDepth();
	void RestoreCustomDepth();

	void Unbind();
	void ResetState();

	TWeakObjectPtr<UWorld> World;
	FWinterSettings Current;

	FDelegateHandle SpawnHandle;
	FTSTicker::FDelegateHandle PendingTicker;

	//actors that just spawned
	TArray<TWeakObjectPtr<AActor>> Pending;
	//actors without mesh
	TArray<TWeakObjectPtr<AActor>> Retry;

	TArray<FComponentOwner> ComponentOwners;

	//ignore no snow meshes
	TSet<TWeakObjectPtr<UMeshComponent>> DecalsOff;
	int32 RefreshCount = 0;
	TWeakObjectPtr<AActor> InstanceManager;
	int32 InstanceManagerSeen = -1;

	//highlight
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TWeakObjectPtr<AActor> HighlightedActor;

	//tracked vehicles
	struct FWatchedVehicle
	{
		TWeakObjectPtr<AActor> Actor;
		TArray<TWeakObjectPtr<UMeshComponent>> Meshes;
		int32 SeenComponents = -1;
	};
	TArray<FWatchedVehicle> Vehicles;
	FDelegateHandle VehiclePostTickHandle;
	bool bVehicleLit = false;

	TMap<TWeakObjectPtr<UClass>, FClassInfo> ClassInfos;
	TMap<TWeakObjectPtr<const UStaticMesh>, EWinterGroup> GroupOfMesh;
	TSet<TWeakObjectPtr<const UStaticMesh>> UnmappedMeshes;
	bool bMeshGroupsFresh = false;
	int32 ScannedClasses = -1;

	int32 SavedCustomDepth = -1;
};


//hook for the outline fix
namespace WinterOutlineHooks
{
	void Install();
	void Remove();
}
