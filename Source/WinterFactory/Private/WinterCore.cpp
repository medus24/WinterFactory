#include "WinterCore.h"
#include "Buildables/FGBuildableFactory.h"
#include "Components/SceneCaptureComponent.h"
#include "Creature/FGCreature.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FGCharacterPlayer.h"
#include "FGItemPickup.h"
#include "FGRainOcclusionActor.h"
#include "FGSkySphere.h"
#include "FGVehicle.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "NiagaraSystem.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "WinterSettings.h"
#include "WinterBuildings.h"

DEFINE_LOG_CATEGORY(LogWinterFactory);

void FWinterFactoryModule::StartupModule()
{
	//Hook for outline fix
	WinterOutlineHooks::Install();
}

void FWinterFactoryModule::ShutdownModule()
{
	//Hook for outline fix
	WinterOutlineHooks::Remove();
}

IMPLEMENT_MODULE(FWinterFactoryModule, WinterFactory)

namespace
{
	//search time already spent this frame
	uint64 SpentFrame = 0;
	double SpentSeconds = 0.0;

	//refused this long: goes first
	constexpr uint64 LongestWait = 12;   //[frames]
	constexpr int32 WorkKinds = int32(EWinterWork::Count);

	struct FFrameShares
	{
		uint64 Frame = 0;
		int32 Left = 0;
		int32 Kept[WorkKinds] = {};      //refused last frame
		int32 Refused[WorkKinds] = {};   //refused this frame
		uint64 Since[WorkKinds] = {};    //first refusal, 0 = not waiting

		void Turn()
		{
			if (Frame == GFrameCounter)
			{
				return;
			}
			//only the frame just before counts
			const bool bNext = GFrameCounter == Frame + 1;
			Frame = GFrameCounter;
			Left = WinterShare::WholeFrame;
			for (int32 Index = 0; Index < WorkKinds; ++Index)
			{
				Kept[Index] = bNext ? Refused[Index] : 0;
				Since[Index] = Kept[Index] > 0 ? Since[Index] : 0;
				Refused[Index] = 0;
			}
		}

		//lower goes first
		int32 Rank(const int32 Index) const
		{
			return Since[Index] != 0 && Frame - Since[Index] >= LongestWait ? Index - WorkKinds : Index;
		}
	} Shares;
}

bool WinterAskFrame(const EWinterWork Work, const int32 Share)
{
	Shares.Turn();
	const int32 Mine = int32(Work);
	Shares.Kept[Mine] = 0;
	int32 Free = Shares.Left;
	for (int32 Index = 0; Index < WorkKinds; ++Index)
	{
		if (Shares.Rank(Index) < Shares.Rank(Mine))
		{
			Free -= Shares.Kept[Index];
		}
	}
	if (Share <= Free)
	{
		Shares.Since[Mine] = 0;
		return true;
	}
	Shares.Refused[Mine] = Share;
	if (Shares.Since[Mine] == 0)
	{
		Shares.Since[Mine] = Shares.Frame;
	}
	return false;
}

void WinterUseFrame(const int32 Share)
{
	Shares.Turn();
	Shares.Left -= Share;
}

void WinterSpentTime(const double Seconds)
{
	if (SpentFrame != GFrameCounter)
	{
		SpentFrame = GFrameCounter;
		SpentSeconds = 0.0;
	}
	SpentSeconds += Seconds;
}

double WinterTimeSpent()
{
	return SpentFrame == GFrameCounter ? SpentSeconds : 0.0;
}

//camera features off
void WinterSwitchOff(USceneCaptureComponent& Camera, TConstArrayView<const TCHAR*> Features)
{
	TArray<FEngineShowFlagsSetting> Settings;
	for (const TCHAR* Feature : Features)
	{
		FEngineShowFlagsSetting& Setting = Settings.AddDefaulted_GetRef();
		Setting.ShowFlagName = Feature;
		Setting.Enabled = false;
	}
	Camera.SetShowFlagSettings(Settings);
}

//check logs
namespace
{
	struct FReport
	{
		FString Text;
		int32 Failures = 0;
		int32 Warnings = 0;

		void Fail(const FString& Name, const FString& Why)
		{
			++Failures;
			Text += FString::Printf(TEXT("\n  FAIL %s: %s"), *Name, *Why);
		}

		void Warn(const FString& Name, const FString& Why)
		{
			++Warnings;
			Text += FString::Printf(TEXT("\n  WARN %s: %s"), *Name, *Why);
		}
	};

	UObject* LoadQuiet(const TCHAR* Path)
	{
		return StaticLoadObject(UObject::StaticClass(), nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	}

	FString ShortName(const TCHAR* Path)
	{
		const FString Full(Path);
		int32 Slash = INDEX_NONE;
		return Full.FindLastChar(TEXT('/'), Slash) ? Full.Mid(Slash + 1) : Full;
	}

	template <typename T>
	T* Need(FReport& Report, const TCHAR* Path)
	{
		T* Object = Cast<T>(LoadQuiet(Path));
		if (!Object)
		{
			Report.Fail(ShortName(Path), TEXT("not found or unexpected"));
		}
		return Object;
	}
}

//start check
FString WinterAssumptions::Check(int32& OutFailures, int32& OutWarnings)
{
	FReport Report;

	//weather
	if (UMaterialParameterCollection* Weather = Need<UMaterialParameterCollection>(Report, WinterGame::WeatherCollection))
	{
		for (const TCHAR* Name : WinterGame::WeatherScalars)
		{
			if (!Weather->GetScalarParameterByName(FName(Name)))
			{
				Report.Fail(FString::Printf(TEXT("MPC_Weather.%s"), Name), TEXT("incorrect parameter"));
			}
		}
	}

	//effects + textures
	for (const TCHAR* Path : { WinterGame::SnowfallSystem, WinterGame::DriftSystem })
	{
		Need<UNiagaraSystem>(Report, Path);
	}
	for (const TCHAR* Path : { WinterGame::SnowNormalTexture, WinterGame::SnowMaskTexture })
	{
		Need<UTexture>(Report, Path);
	}

	//patterns
	if (UMaterialInterface* Pattern = Need<UMaterialInterface>(Report, WinterGame::PatternMaterial))
	{
		TArray<FMaterialParameterInfo> Scalars;
		TArray<FMaterialParameterInfo> Vectors;
		TArray<FGuid> Ids;
		Pattern->GetAllScalarParameterInfo(Scalars, Ids);
		Ids.Reset();
		Pattern->GetAllVectorParameterInfo(Vectors, Ids);
		const auto Has = [](const TArray<FMaterialParameterInfo>& List, const TCHAR* Name)
		{
			return List.ContainsByPredicate([Name](const FMaterialParameterInfo& Info) { return Info.Name == FName(Name); });
		};
		if (!Has(Vectors, WinterGame::PatternColorParameter))
		{
			Report.Warn(FString::Printf(TEXT("MM_BakedStencil_01.%s"), WinterGame::PatternColorParameter), TEXT("pattern material incorrect"));
		}
		if (!Has(Scalars, WinterGame::PatternOpacityParameter))
		{
			Report.Warn(FString::Printf(TEXT("MM_BakedStencil_01.%s"), WinterGame::PatternOpacityParameter), TEXT("pattern material incorrect"));
		}
	}

	//terrain
	Need<UClass>(Report, WinterGame::LandscapeActorClass);
	Need<UClass>(Report, WinterGame::LandscapeComponentClass);

	//player sliding
	if (!AFGCharacterPlayer::StaticClass()->FindFunctionByName(FName(WinterGame::PlayerSlidingFunction)))
	{
		Report.Warn(FString::Printf(TEXT("FGCharacterPlayer.%s"), WinterGame::PlayerSlidingFunction), TEXT("sliding function not found"));
	}

	//mute rain
	{
		const UClass* RainAudio = FindObject<UClass>(nullptr, WinterGame::RainAudioClass);
		for (const TCHAR* Name : { WinterGame::RainAudioActiveFunction, WinterGame::RainAudioEnableFunction, WinterGame::RainAudioDisableFunction })
		{
			if (!RainAudio || !RainAudio->FindFunctionByName(FName(Name)))
			{
				Report.Warn(FString::Printf(TEXT("FGRainAudioSubsystem.%s"), Name), TEXT("mute rain function not found"));
			}
		}
		TArray<const TCHAR*> Sounds = { WinterGame::RainStartSoundProperty, WinterGame::RainStopSoundProperty };
		for (const TCHAR* Name : WinterGame::RainSpotSoundProperties)
		{
			Sounds.Add(Name);
		}
		for (const TCHAR* Name : Sounds)
		{
			if (!RainAudio || !RainAudio->FindPropertyByName(FName(Name)))
			{
				Report.Warn(FString::Printf(TEXT("FGRainAudioSubsystem.%s"), Name), TEXT("mute rain sound not found"));
			}
		}
	}

	//cover from the rain system
	{
		const UClass* Rain = FindObject<UClass>(nullptr, WinterGame::RainRenderingClass);
		for (const TCHAR* Name : { WinterGame::RainIntensityFunction, WinterGame::SetRainIntensityFunction })
		{
			if (!Rain || !Rain->FindFunctionByName(FName(Name)))
			{
				Report.Fail(FString::Printf(TEXT("FGRainRenderingSubsystem.%s"), Name), TEXT("buildings will not keep the snow off"));
			}
		}
		if (!AFGSkySphere::StaticClass()->FindPropertyByName(FName(WinterGame::RainCaptureProperty)))
		{
			Report.Fail(FString::Printf(TEXT("FGSkySphere.%s"), WinterGame::RainCaptureProperty), TEXT("building map not found"));
		}
		if (!AFGStaticWorldRainOcclusionManager::StaticClass()->FindFunctionByName(FName(WinterGame::TerrainLookupFunction)))
		{
			Report.Warn(FString::Printf(TEXT("FGStaticWorldRainOcclusionManager.%s"), WinterGame::TerrainLookupFunction), TEXT("terrain cover not found"));
		}
		if (URainOcclusionWorldSubsystem::StaticClass()->GetPropertiesSize() != sizeof(URainOcclusionWorldSubsystem)
			|| !URainOcclusionWorldSubsystem::StaticClass()->FindPropertyByName(FName(WinterGame::RainShapeAnchorProperty)))
		{
			Report.Warn(TEXT("URainOcclusionWorldSubsystem"), TEXT("buildings keep the snow off within 100 m only"));
		}
	}

	//console
	for (const TCHAR* Name : WinterGame::ConsoleVariables)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (!Variable)
		{
			Report.Fail(Name, TEXT("console variable not found"));
		}
	}
	if (const IConsoleVariable* DBuffer = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DBuffer")))
	{
		if (DBuffer->GetInt() != 0)
		{
			Report.Warn(TEXT("r.DBuffer"), TEXT("DBuffer present"));
		}
	}

	//custom assets
	for (const TCHAR* Path : { WinterGame::ModCollection, WinterGame::ModFogMaterial, WinterGame::ModSnowflakeMaterial, WinterGame::ModSnowflakeMesh, WinterGame::ModPatternDiffMaterial, WinterGame::ModImprintStampMaterial, WinterGame::ModImprintFarMaterial, WinterGame::ModImprintCopyMaterial })
	{
		Need<UObject>(Report, Path);
	}
	for (const TCHAR* Name : WinterGame::ModDecalInstances)
	{
		const FString Path = FString::Printf(TEXT("/WinterFactory/Materials/%s.%s"), Name, Name);
		Need<UMaterialInterface>(Report, *Path);
	}

	OutFailures = Report.Failures;
	OutWarnings = Report.Warnings;
	return Report.Text;
}

//actor cache per world
FWinterActorCache::~FWinterActorCache()
{
	Stop();
}

template <typename TActor>
void FWinterActorCache::SeedBucket(UWorld& InWorld, TCacheBucket<TActor>& Bucket)
{
	ForEachObjectOfClass(TActor::StaticClass(), [&InWorld, &Bucket](UObject* Object)
	{
		if (TActor* Actor = Cast<TActor>(Object))
		{
			if (IsValid(Actor) && Actor->GetWorld() == &InWorld && !Actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
			{
				Bucket.Add(Actor);
			}
		}
	}, true);
}

void FWinterActorCache::Start(UWorld& InWorld)
{
	if (WorldPtr.Get() == &InWorld)
	{
		return;
	}
	Stop();

	WorldPtr = &InWorld;
	SpawnHandle = InWorld.AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateRaw(this, &FWinterActorCache::OnActorSpawned));
	DestroyHandle = InWorld.AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateRaw(this, &FWinterActorCache::OnActorDestroyed));
	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddRaw(this, &FWinterActorCache::OnLevelAdded);

	SeedBucket(InWorld, Players);
	SeedBucket(InWorld, Creatures);
	SeedBucket(InWorld, Vehicles);
	SeedBucket(InWorld, ItemPickups);
	SeedBucket(InWorld, Factories);
}

void FWinterActorCache::Stop()
{
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	LevelAddedHandle.Reset();

	if (UWorld* World = WorldPtr.Get())
	{
		World->RemoveOnActorSpawnedHandler(SpawnHandle);
		World->RemoveOnActorDestroyedHandler(DestroyHandle);
	}
	SpawnHandle.Reset();
	DestroyHandle.Reset();
	WorldPtr.Reset();

	Players.Reset();
	Creatures.Reset();
	Vehicles.Reset();
	ItemPickups.Reset();
	Factories.Reset();
}

const TArray<TWeakObjectPtr<AFGCharacterPlayer>>& FWinterActorCache::GetPlayers()
{
	Players.Prune();
	return Players.Items;
}

const TArray<TWeakObjectPtr<AFGCreature>>& FWinterActorCache::GetCreatures()
{
	Creatures.Prune();
	return Creatures.Items;
}

const TArray<TWeakObjectPtr<AFGVehicle>>& FWinterActorCache::GetVehicles()
{
	Vehicles.Prune();
	return Vehicles.Items;
}

const TArray<TWeakObjectPtr<AFGItemPickup>>& FWinterActorCache::GetItemPickups()
{
	ItemPickups.Prune();
	return ItemPickups.Items;
}

const TArray<TWeakObjectPtr<AFGBuildableFactory>>& FWinterActorCache::GetFactories()
{
	Factories.Prune();
	return Factories.Items;
}

void FWinterActorCache::TrackActor(AActor* Actor)
{
	UWorld* World = WorldPtr.Get();
	if (!World || !Actor || !IsValid(Actor) || Actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Actor->GetWorld() != World)
	{
		return;
	}
	if (AFGCharacterPlayer* Player = Cast<AFGCharacterPlayer>(Actor))
	{
		Players.Add(Player);
	}
	else if (AFGCreature* Creature = Cast<AFGCreature>(Actor))
	{
		Creatures.Add(Creature);
	}
	else if (AFGVehicle* Vehicle = Cast<AFGVehicle>(Actor))
	{
		Vehicles.Add(Vehicle);
	}
	else if (AFGItemPickup* Pickup = Cast<AFGItemPickup>(Actor))
	{
		ItemPickups.Add(Pickup);
	}
	else if (AFGBuildableFactory* Factory = Cast<AFGBuildableFactory>(Actor))
	{
		Factories.Add(Factory);
	}
}

void FWinterActorCache::OnActorSpawned(AActor* Actor)
{
	TrackActor(Actor);
}

void FWinterActorCache::OnLevelAdded(ULevel* Level, UWorld* World)
{
	if (!Level || World != WorldPtr.Get())
	{
		return;
	}
	for (AActor* Actor : Level->Actors)
	{
		TrackActor(Actor);
	}
}

void FWinterActorCache::OnActorDestroyed(AActor* Actor)
{
	if (!Actor)
	{
		return;
	}
	if (Actor->IsA<AFGCharacterPlayer>())
	{
		Players.Remove(Actor);
	}
	else if (Actor->IsA<AFGCreature>())
	{
		Creatures.Remove(Actor);
	}
	else if (Actor->IsA<AFGVehicle>())
	{
		Vehicles.Remove(Actor);
	}
	else if (Actor->IsA<AFGItemPickup>())
	{
		ItemPickups.Remove(Actor);
	}
	else if (Actor->IsA<AFGBuildableFactory>())
	{
		Factories.Remove(Actor);
	}
}
