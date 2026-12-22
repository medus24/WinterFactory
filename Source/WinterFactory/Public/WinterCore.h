#pragma once

#include "CoreMinimal.h"
#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectKey.h"

class UWorld;
class ULevel;
class USceneCaptureComponent;
class AActor;
class AFGCharacterPlayer;
class AFGCreature;
class AFGVehicle;
class AFGItemPickup;
class AFGBuildableFactory;

//log channel
DECLARE_LOG_CATEGORY_EXTERN(LogWinterFactory, Log, All);

//base module class
class FWinterFactoryModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

//game assets
//cover is looked at again this long after the maps start (updates are 1/4 s: 5, 15, 60 s)
inline bool WinterSettleCheck(const int32 Update)
{
	return Update == 20 || Update == 60 || Update == 240;
}

namespace WinterGame
{
	//weather
	inline const TCHAR* const WeatherCollection = TEXT("/Game/FactoryGame/-Shared/Collections/WeatherSystem/MPC_Weather.MPC_Weather");
	inline const TCHAR* const WeatherScalars[] = { TEXT("Rain"), TEXT("WorldWetness"), TEXT("Snow"), TEXT("WindStrength"), TEXT("WindSpeed"), TEXT("WindMacroStrength"), TEXT("WindMicroStrength") };

	//snowfall + snowdrift
	inline const TCHAR* const SnowfallSystem = TEXT("/Game/FactoryGame/VFX/Misc/Event/Christmas/NS_Snowing.NS_Snowing");
	inline const TCHAR* const DriftSystem = TEXT("/Game/FactoryGame/VFX/World/Weather/Niagara/NS_Desert_Dune_Wind.NS_Desert_Dune_Wind");
	inline const TCHAR* const RainSystemName = TEXT("NS_Rain");

	//game's rain system
	inline const TCHAR* const RainRenderingClass = TEXT("/Script/RainRendering.FGRainRenderingSubsystem");
	inline const TCHAR* const RainIntensityFunction = TEXT("GetRainIntensity");
	inline const TCHAR* const SetRainIntensityFunction = TEXT("SetWetnessIntensity");
	inline const TCHAR* const RainCaptureProperty = TEXT("mRainOcclusionSceneCapture2DComponent");
	//property before the shapes list
	inline const TCHAR* const RainShapeAnchorProperty = TEXT("DefaultMesh");
	//terrain tile capture height
	inline const TCHAR* const TerrainLookupFunction = TEXT("GetOcclusionDataForWorldLocation");
	inline const TCHAR* const TerrainCellProperty = TEXT("CellSize");
	inline const TCHAR* const TerrainOverProperty = TEXT("OverCapture");
	inline const TCHAR* const TerrainEmptyProperty = TEXT("mDisabledTileTextureFallBack");
	constexpr float TerrainCaptureZ = 40000.0f;

	//player snow
	inline const TCHAR* const PlayerBodyProperty = TEXT("mMesh3P");
	inline const TCHAR* const PlayerHelmetProperty = TEXT("mHelmetMesh");
	inline const TCHAR* const PlayerShoulderBones[2] = { TEXT("upperarm_l"), TEXT("upperarm_r") };
	inline const TCHAR* const PlayerBackBone = TEXT("spine_03");
	
	//terrain + edible plants (plain snow)
	inline const TCHAR* const LandscapeActorClass = TEXT("/Script/Landscape.LandscapeProxy");
	inline const TCHAR* const LandscapeComponentClass = TEXT("/Script/Landscape.LandscapeComponent");
	inline const TCHAR* const HLODActorClass = TEXT("/Script/Engine.WorldPartitionHLOD");
	inline const TCHAR* const EdibleClass = TEXT("/Game/FactoryGame/World/Benefit/BP_Edible.BP_Edible_C");
	inline const TCHAR* const RockMeshFolder = TEXT("/Game/FactoryGame/World/Environment/Rock/");

	//player footprints
	inline const TCHAR* const PlayerAnkleBones[2] = { TEXT("foot_l"), TEXT("foot_r") };
	inline const TCHAR* const PlayerToeBones[2] = { TEXT("ball_l"), TEXT("ball_r") };
	inline const TCHAR* const PlayerSlidingFunction = TEXT("IsSliding");

	//snow texture
	inline const TCHAR* const SnowNormalTexture = TEXT("/Game/FactoryGame/Events/Christmas/Textures/Snow_normal.Snow_normal");
	inline const TCHAR* const SnowMaskTexture = TEXT("/Game/FactoryGame/Events/Christmas/Textures/Snow_MREO.Snow_MREO");

	//patterns
	inline const TCHAR* const PatternMaterial = TEXT("/Game/FactoryGame/MasterMaterials/MM_BakedStencil_01.MM_BakedStencil_01");
	inline const TCHAR* const PatternColorParameter = TEXT("StencilColor");
	inline const TCHAR* const PatternOpacityParameter = TEXT("StencilOpacity");

	//mute rain
	inline const TCHAR* const WeatherSoundEventProperty = TEXT("Audio_WeatherEvent");
	inline const TCHAR* const WeatherSoundStateProperty = TEXT("Audio_WeatherState");
	inline const TCHAR* const RainAudioClass = TEXT("/Script/FactoryGame.FGRainAudioSubsystem");
	inline const TCHAR* const RainAudioActiveFunction = TEXT("IsRainAudioActive");
	inline const TCHAR* const RainAudioEnableFunction = TEXT("EnableRainAudio");
	inline const TCHAR* const RainAudioDisableFunction = TEXT("DisableRainAudio");
	//rain sounds
	inline const TCHAR* const RainStartSoundProperty = TEXT("mRainBedStartSound");
	inline const TCHAR* const RainStopSoundProperty = TEXT("mRainBedStopSound");
	inline const TCHAR* const RainSpotSoundProperties[] = { TEXT("mBuildingsRainEvent"), TEXT("mFoliageRainEvent"), TEXT("mGroundRainEvent") };
	inline const TCHAR* const RainLoudnessParameter = TEXT("/Game/WwiseAudio/Game_Parameters/World/Weather/Weather_Rain_Intensity.Weather_Rain_Intensity");
	inline const TCHAR* const AudioLibraryClass = TEXT("/Script/AkAudio.AkGameplayStatics");
	inline const TCHAR* const SetParameterFunction = TEXT("SetGlobalRTPCValue");
	constexpr float MenuRainLoudness = 0.4f;
	inline const TCHAR* const WeatherClearClass = TEXT("/Game/FactoryGame/World/Environment/Weather/BP_Weather_Clear.BP_Weather_Clear_C");
	inline const TCHAR* const WeatherRainClasses[] = {
		TEXT("/Game/FactoryGame/World/Environment/Weather/BP_Weather_Rain_Light.BP_Weather_Rain_Light_C"),
		TEXT("/Game/FactoryGame/World/Environment/Weather/BP_Weather_Rain_Medium.BP_Weather_Rain_Medium_C"),
		TEXT("/Game/FactoryGame/World/Environment/Weather/BP_Weather_Rain_Heavy.BP_Weather_Rain_Heavy_C"),
		TEXT("/Game/FactoryGame/World/Environment/Weather/BP_Weather_Thunderstorm.BP_Weather_Thunderstorm_C"),
	};

	//aurora boost
	inline const TCHAR* const AuroraParameter = TEXT("Aurora");

	//console
	inline const TCHAR* const ConsoleVariables[] = { TEXT("r.CustomDepth"), TEXT("r.CustomDepth.Order"), TEXT("r.DBuffer") };

	//custom assets
	inline const TCHAR* const ModCollection = TEXT("/WinterFactory/Materials/MPC_Winter.MPC_Winter");
	inline const TCHAR* const ModFogMaterial = TEXT("/WinterFactory/Materials/M_WinterOverlay.M_WinterOverlay");
	inline const TCHAR* const ModGlassSnowMaterial = TEXT("/WinterFactory/Materials/M_SnowGlass.M_SnowGlass");
	inline const TCHAR* const ModSnowflakeMaterial = TEXT("/WinterFactory/Materials/M_SnowFlake.M_SnowFlake");
	inline const TCHAR* const ModSnowflakeMesh = TEXT("/WinterFactory/Materials/SM_SnowFlakes.SM_SnowFlakes");
	inline const TCHAR* const ModPatternDiffMaterial = TEXT("/WinterFactory/Materials/M_PatternDiff.M_PatternDiff");
	inline const TCHAR* const ModImprintStampMaterial = TEXT("/WinterFactory/Materials/M_ImprintStamp.M_ImprintStamp");
	inline const TCHAR* const ModImprintFarMaterial = TEXT("/WinterFactory/Materials/M_ImprintFar.M_ImprintFar");
	inline const TCHAR* const ModImprintCopyMaterial = TEXT("/WinterFactory/Materials/M_ImprintCopy.M_ImprintCopy");
	inline const TCHAR* const ModDecalInstances[] = { TEXT("MI_Decal"), TEXT("MI_Decal_NoHide"), TEXT("MI_DecalFlat"), TEXT("MI_DecalFlat_NoHide") };
}

//off for the mod's cameras
namespace WinterCamera
{
	//depth only
	inline const TCHAR* const DepthOff[] = {
		TEXT("Lighting"), TEXT("PostProcessing"), TEXT("DynamicShadows"), TEXT("ContactShadows"), TEXT("AmbientOcclusion"),
		TEXT("GlobalIllumination"), TEXT("SkyLighting"), TEXT("ReflectionEnvironment"), TEXT("ScreenSpaceReflections"),
		TEXT("Fog"), TEXT("VolumetricFog"), TEXT("Atmosphere"), TEXT("Cloud"), TEXT("Decals"), TEXT("Translucency"),
		TEXT("Particles"), TEXT("AntiAliasing"), TEXT("TemporalAA"), TEXT("Bloom"), TEXT("MotionBlur"),
	};

	//color only
	inline const TCHAR* const ColorOff[] = {
		TEXT("Fog"), TEXT("VolumetricFog"), TEXT("Cloud"), TEXT("Decals"), TEXT("Translucency"), TEXT("Particles"), TEXT("AmbientOcclusion"),
	};
}

//through ShowFlagSettings, else reset
void WinterSwitchOff(USceneCaptureComponent& Camera, TConstArrayView<const TCHAR*> Features);

//where an instance is, without building its full transform
template <typename TMatrix>
inline FVector WinterInstanceLocation(const TMatrix& InstMatrix, const FTransform& CompTransform, const bool bCompIdentity)
{
	FVector Loc(InstMatrix.M[3][0], InstMatrix.M[3][1], InstMatrix.M[3][2]);
	return bCompIdentity ? Loc : CompTransform.TransformPosition(Loc);
}

//heavy work shares each frame, highest first
enum class EWinterWork : uint8
{
	CoverPictures,    //roof maps
	PatternPictures,
	Marks,            //building marks
	Shapes,           //roof shape copies
	PatternCopies,
	Natural,          //plain snow tags
	Foliage,
	Footprints,       //last, needed least
	Count,
};

//shares of a frame, out of 100
namespace WinterShare
{
	constexpr int32 WholeFrame = 100;
	constexpr int32 Picture = WholeFrame;
	constexpr int32 FarFootprints = 50;
	constexpr int32 ShapeCopy = 50;
	constexpr int32 PatternCopy = 50;
	constexpr int32 NaturalTag = 33;
	constexpr int32 Foliage = 16;
	constexpr int32 LightweightMark = 12;
	constexpr int32 Mark = 3;
}

//is there room, a refusal keeps room in the next frame
bool WinterAskFrame(EWinterWork Work, int32 Share);
//what was used of this frame
void WinterUseFrame(int32 Share);

//search time already spent this frame
void WinterSpentTime(double Seconds);
double WinterTimeSpent();

//both at once
inline bool WinterTakeFrame(EWinterWork Work, int32 Share)
{
	if (!WinterAskFrame(Work, Share))
	{
		return false;
	}
	WinterUseFrame(Share);
	return true;
}

//internal settings
namespace WinterTuning
{
	//mover cover ray length
	constexpr float MoverRayLength = 30000.0f;
}


//tracked actors per world (avoids repeated ForEachObjectOfClass scans)
class WINTERFACTORY_API FWinterActorCache
{
public:
	~FWinterActorCache();

	void Start(UWorld& InWorld);
	void Stop();

	const TArray<TWeakObjectPtr<AFGCharacterPlayer>>& GetPlayers();
	const TArray<TWeakObjectPtr<AFGCreature>>& GetCreatures();
	const TArray<TWeakObjectPtr<AFGVehicle>>& GetVehicles();
	const TArray<TWeakObjectPtr<AFGItemPickup>>& GetItemPickups();
	const TArray<TWeakObjectPtr<AFGBuildableFactory>>& GetFactories();

private:
	void OnActorSpawned(AActor* Actor);
	void OnActorDestroyed(AActor* Actor);
	void OnLevelAdded(ULevel* Level, UWorld* World);
	void TrackActor(AActor* Actor);

	template <typename TActor>
	struct TCacheBucket
	{
		TArray<TWeakObjectPtr<TActor>> Items;
		TMap<FObjectKey, int32> Indices;

		void Add(TActor* Actor)
		{
			const FObjectKey Key(Actor);
			if (!Indices.Contains(Key))
			{
				Indices.Add(Key, Items.Add(Actor));
			}
		}

		void Remove(const AActor* Actor)
		{
			const FObjectKey Key(Actor);
			const int32* Found = Indices.Find(Key);
			if (!Found)
			{
				return;
			}
			const int32 Idx = *Found;
			const int32 Last = Items.Num() - 1;
			if (Idx != Last)
			{
				Items[Idx] = Items[Last];
				if (const TActor* Moved = Items[Idx].Get())
				{
					Indices.Add(FObjectKey(Moved), Idx);
				}
			}
			Items.Pop(EAllowShrinking::No);
			Indices.Remove(Key);
		}

		void Prune()
		{
			bool bAnyStale = false;
			for (const TWeakObjectPtr<TActor>& Weak : Items)
			{
				const TActor* Actor = Weak.Get();
				if (!Actor || !IsValid(Actor))
				{
					bAnyStale = true;
					break;
				}
			}
			if (!bAnyStale)
			{
				return;
			}
			Items.RemoveAllSwap([](const TWeakObjectPtr<TActor>& Weak)
			{
				const TActor* Actor = Weak.Get();
				return !Actor || !IsValid(Actor);
			}, EAllowShrinking::No);
			Indices.Reset();
			Indices.Reserve(Items.Num());
			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				if (const TActor* Actor = Items[Index].Get())
				{
					Indices.Add(FObjectKey(Actor), Index);
				}
			}
		}

		void Reset()
		{
			Items.Reset();
			Indices.Reset();
		}
	};

	template <typename TActor>
	static void SeedBucket(UWorld& InWorld, TCacheBucket<TActor>& Bucket);

	TWeakObjectPtr<UWorld> WorldPtr;
	FDelegateHandle SpawnHandle;
	FDelegateHandle DestroyHandle;
	FDelegateHandle LevelAddedHandle;

	TCacheBucket<AFGCharacterPlayer> Players;
	TCacheBucket<AFGCreature> Creatures;
	TCacheBucket<AFGVehicle> Vehicles;
	TCacheBucket<AFGItemPickup> ItemPickups;
	TCacheBucket<AFGBuildableFactory> Factories;
};

//start check
namespace WinterAssumptions
{
	FString Check(int32& OutFailures, int32& OutWarnings);
}
