#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/WorldSubsystem.h"
#include "WinterCore.h"
#include "WinterAtmosphere.h"
#include "WinterRainMap.h"
#include "WinterWallMap.h"
#include "WinterSnow.h"
#include "WinterSettings.h"
#include "WinterBuildings.h"
#include "WinterWorldSubsystem.generated.h"

//owns every feature
UCLASS()
class WINTERFACTORY_API UWinterWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//subsystem of this world
	static UWinterWorldSubsystem* Get(const UObject* WorldContext);

	//world start + end
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	//no tick
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;

private:
	//periodic check
	bool CheckSettings(float DeltaTime);

	//game's shapes changed
	UFUNCTION()
	void OnRainShapesChanged();

	//apply settings
	void ApplySettings(const FWinterSettings& NewSettings);

	//game update check
	void CheckGameAssumptions();

	//console variables
	void ApplyCVars(const FString& Text);

	//return to default
	void RestoreCVars();

	FWinterSettings AppliedSettings;

	//shared actor cache
	FWinterActorCache ActorCache;

	//features
	FWinterOverlay Overlay;             //overlay (far snow)
	FWinterStencilMarker StencilMarker; //markers
	FWinterWeather Weather;             //weather
	FWinterFog Fog;                     //height fog
	FWinterSnowfall Snowfall;           //snowfall
	FWinterRainMap RainMap;             //cover: the game's rain maps
	FWinterWallMap WallMap;             //cover: walls keep the soft snow out
	FWinterPatternMask PatternMask;     //clear patterns
	FWinterGroundMap GroundMap;         //warm machines
	FWinterImprints Imprints;           //footprints
	FWinterSnowDecal SnowDecal;         //snow

	//console variables before the mod
	TMap<FString, FString> OriginalCVars;
	FString AppliedCVars;

	//delay before game check
	int32 CheckTicks = 0;
	bool bReadSettings = false;
	bool bAssumptionsChecked = false;
	//stopped by the weather list
	bool bWinterAway = false;

	//keeps running while paused
	FTSTicker::FDelegateHandle SettingsTickerHandle;
};
