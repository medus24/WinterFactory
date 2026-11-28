#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class UWorld;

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
namespace WinterGame
{
	//weather
	inline const TCHAR* const WeatherCollection = TEXT("/Game/FactoryGame/-Shared/Collections/WeatherSystem/MPC_Weather.MPC_Weather");
	inline const TCHAR* const WeatherScalars[] = { TEXT("Rain"), TEXT("WorldWetness"), TEXT("Snow"), TEXT("WindStrength"), TEXT("WindSpeed"), TEXT("WindMacroStrength"), TEXT("WindMicroStrength") };

	//snowfall + snowdrift
	inline const TCHAR* const SnowfallSystem = TEXT("/Game/FactoryGame/VFX/Misc/Event/Christmas/NS_Snowing.NS_Snowing");
	inline const TCHAR* const DriftSystem = TEXT("/Game/FactoryGame/VFX/World/Weather/Niagara/NS_Desert_Dune_Wind.NS_Desert_Dune_Wind");
	inline const TCHAR* const RainSystemName = TEXT("NS_Rain");

	//player snow
	inline const TCHAR* const PlayerBodyProperty = TEXT("mMesh3P");
	inline const TCHAR* const PlayerHelmetProperty = TEXT("mHelmetMesh");
	inline const TCHAR* const PlayerShoulderBones[2] = { TEXT("upperarm_l"), TEXT("upperarm_r") };
	inline const TCHAR* const PlayerBackBone = TEXT("spine_03");
	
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
	inline const TCHAR* const ConsoleVariables[] = { TEXT("r.CustomDepth"), TEXT("r.CustomDepth.Order"), TEXT("r.AOGlobalDistanceField.FastCameraMode"), TEXT("r.AOGlobalDistanceField.NumClipmaps"), TEXT("r.DBuffer") };

	//custom assets
	inline const TCHAR* const ModCollection = TEXT("/WinterFactory/Materials/MPC_Winter.MPC_Winter");
	inline const TCHAR* const ModFogMaterial = TEXT("/WinterFactory/Materials/M_WinterOverlay.M_WinterOverlay");
	inline const TCHAR* const ModAccumulateMaterial = TEXT("/WinterFactory/Materials/M_SkyAccumulate.M_SkyAccumulate");
	inline const TCHAR* const ModPatternDiffMaterial = TEXT("/WinterFactory/Materials/M_PatternDiff.M_PatternDiff");
	inline const TCHAR* const ModImprintStampMaterial = TEXT("/WinterFactory/Materials/M_ImprintStamp.M_ImprintStamp");
	inline const TCHAR* const ModImprintFarMaterial = TEXT("/WinterFactory/Materials/M_ImprintFar.M_ImprintFar");
	inline const TCHAR* const ModImprintCopyMaterial = TEXT("/WinterFactory/Materials/M_ImprintCopy.M_ImprintCopy");
	inline const TCHAR* const ModDecalInstances[] = { TEXT("MI_Decal"), TEXT("MI_Decal_NoHide"), TEXT("MI_DecalFlat"), TEXT("MI_DecalFlat_NoHide") };
}

//internal settings
namespace WinterTuning
{
	//ray steps - 34 = +- 165 m
	constexpr int32 SkySteps = 34;

	//ray advancement - max(0.8 x nearest surface, 20cm + SkyGrowth x length)
	constexpr float SkyGrowth = 0.10f;

	//max ray length
	constexpr float SkyLength = 15000.0f;

	//ray hit - 15cm + SkyHit x cell size
	constexpr float SkyHit = 0.6f;

	//ray cone size 0 = binary, 2 = 30°
	constexpr float SkyCone = 2.0f;

	//min ray angle
	constexpr float SkyHorizon = 15.0f;

	//ray weight - cos(polar)^SkyDown
	constexpr float SkyDown = 0.0f;

	//ray vertical angle 
	constexpr float SkyHistoryTopDegrees = 10.0f;
}


//start check
namespace WinterAssumptions
{
	FString Check(int32& OutFailures, int32& OutWarnings);
}
