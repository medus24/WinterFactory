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

	//RayTraced Snow
	UPROPERTY() bool bSkyHide = true;

	//Snow grain [cm]
	UPROPERTY() float SkyGrain = 5.0f;

	static constexpr float SkySoft = 0.22f;

	//Roof angle
	UPROPERTY() float SkyHigh = 0.55f;

	static constexpr float SkyLow = 0.05f;

	//Cover render distance [m]
	UPROPERTY() float SkyHistoryRange = 250.0f;

	int32 SkyVolumeLevels() const
	{
		const float Cell = FMath::Max(SkyVolumeCell, 1.0f);
		return FMath::Clamp(FMath::CeilToInt(FMath::Log2(FMath::Max(SkyHistoryRange * 100.0f, 1.0f) / (32.0f * Cell))) + 1, 1, 6);
	}

	//Cover edge [cm]
	UPROPERTY() float SkyPatch = 120.0f;

	static constexpr float SkyVolumeCell = 25.0f;

	//Machine heat
	UPROPERTY() bool bWarmMachines = false;

	//Uncover patterns
	UPROPERTY() bool bPatternsClear = true;

	//SNOWFALL

	//Snowfall
	UPROPERTY() bool bSnowfall = true;

	//Snowfall intensity
	UPROPERTY() float SnowAmount = 2.5f;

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

	//WEATHER

	//Weather variety
	UPROPERTY() bool bWeatherVariety = true;

	//Weather speed
	UPROPERTY() float WeatherSpeed = 4.0f;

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
