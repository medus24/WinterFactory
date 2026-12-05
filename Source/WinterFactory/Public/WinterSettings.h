#pragma once

#include "CoreMinimal.h"
#include "WinterSettings.generated.h"

class UWorld;

inline const TCHAR* const WinterConfigModReference = TEXT("WinterFactory");


USTRUCT()
struct WINTERFACTORY_API FWinterSettings
{
	GENERATED_BODY()

	//Enabled
	UPROPERTY() bool bEnabled = true;

	//SNOW

	//Footprints
	UPROPERTY() bool bFootprints = true;

	//Footprint duration [s]
	UPROPERTY() float FootprintSeconds = 30.0f;

	//Fopundations
	UPROPERTY() bool bFoundationSnow = true;

	//Structures
	UPROPERTY() bool bStructureSnow = true;

	//Vehicles
	UPROPERTY() bool bIcedVehicles = true;

	//Items
	UPROPERTY() bool bFrozenItems = true;

	//Ficsmas tree
	UPROPERTY() bool bTreeSnow = true;

	//Signs
	UPROPERTY() bool bSignSnow = true;

	//Creatures
	UPROPERTY() bool bSnowCreatures = true;

	//Player
	UPROPERTY() bool bSnowPlayers = true;

	//Production
	UPROPERTY() bool bProductionSnow = false;

	//Rails
	UPROPERTY() bool bRailSnow = false;

	//Other
	UPROPERTY() bool bOtherSnow = false;

	//Snow texture
	UPROPERTY() float SnowTexture = 0.24f;

	//Real snow texture
	UPROPERTY() bool bRealSnowTexture = true;

	//Hide block texture
	UPROPERTY() bool bFlatSnow = true;

	//flat snow kinds
	UPROPERTY() bool bFlatTerrain = false;
	UPROPERTY() bool bFlatCliffs = false;
	UPROPERTY() bool bFlatRocks = false;
	UPROPERTY() bool bFlatTrees = true;
	UPROPERTY() bool bFlatBushes = true;
	UPROPERTY() bool bFlatGrass = true;
	UPROPERTY() bool bFlatPlants = false;
	UPROPERTY() bool bFlatResourceNodes = true;
	UPROPERTY() bool bFlatOther = false;

	//Snow hidden under cover
	UPROPERTY() bool bSkyHide = true;

	//Snow grain [cm]
	UPROPERTY() float SkyGrain = 5.0f;

	//Roof angle
	UPROPERTY() float SkyHigh = 0.35f;

	static constexpr float SkyLow = 0.05f;

	//Cover render distance [m]
	UPROPERTY() float SkyHistoryRange = 250.0f;

	//cover edge length, 120 = normal
	UPROPERTY() float SkyPatch = 120.0f;

	//Machine heat
	UPROPERTY() bool bWarmMachines = false;

	//Uncover patterns
	UPROPERTY() bool bPatternsClear = true;

	//SNOWFALL

	//Snowfall
	UPROPERTY() bool bSnowfall = true;

	//Snowfall intensity
	UPROPERTY() float SnowAmount = 2.5f;

	//Snowfall render distance [m]
	UPROPERTY() float SnowfallRange = 5.0f;

	static constexpr float SnowMin = 2.0f;

	static constexpr float SnowSize = 1.0f;

	//Snow drift
	UPROPERTY() bool bSnowDrift = true;

	//Snow drift intensity 
	UPROPERTY() float DriftAmount = 4.0f;

	//No snowfall under cover
	UPROPERTY() bool bSnowfallCover = true;

	//Mute rain
	UPROPERTY() bool bMuteRain = true;

	//weathers with snow
	UPROPERTY() bool bSnowInClear = true;
	UPROPERTY() bool bSnowInDefault = true;
	UPROPERTY() bool bSnowInOvercast = true;
	UPROPERTY() bool bSnowInWindy = true;
	UPROPERTY() bool bSnowInLightRain = true;
	UPROPERTY() bool bSnowInMediumRain = true;
	UPROPERTY() bool bSnowInHeavyRain = true;
	UPROPERTY() bool bSnowInThunderstorm = true;
	UPROPERTY() bool bSnowInRainbow = true;
	UPROPERTY() bool bSnowInAurora = true;

	//WEATHER

	//Weather variety
	UPROPERTY() bool bWeatherVariety = true;

	//Stronger wind
	UPROPERTY() bool bStrongerWind = true;

	//Wind boost
	UPROPERTY() float WindBoost = 1.4f;

	//Aurora boost
	UPROPERTY() float AuroraBoost = 1.6f;

	//FOG

	//Background fog
	UPROPERTY() bool bAltitudeFog = true;

	//Background fog start
	UPROPERTY() float FogNear = 0.67f;

	//Corrected fog
	UPROPERTY() bool bFogCorrection = true;

	//Fog brightness
	UPROPERTY() float FogBrightness = 1.2f;


	static constexpr float FogColorKeep = 0.25f;

	static constexpr float FogScale = 0.0f;

	bool operator==(const FWinterSettings&) const = default;

	static FWinterSettings Read(const UWorld* World);
};
