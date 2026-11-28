#pragma once
#include "CoreMinimal.h"
#include "Configuration/ConfigManager.h"
#include "Engine/Engine.h"
#include "WinterFactory_ConfigurationStruct.generated.h"

/* Struct generated from Mod Configuration Asset '/WinterFactory/WinterFactory_Configuration' */
USTRUCT(BlueprintType)
struct FWinterFactory_ConfigurationStruct {
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadWrite)
    bool Enabled{};

    UPROPERTY(BlueprintReadWrite)
    bool FoundationSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool StructureSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool IcedVehicles{};

    UPROPERTY(BlueprintReadWrite)
    bool FrozenItems{};

    UPROPERTY(BlueprintReadWrite)
    bool TreeSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool SignSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool SnowCreatures{};

    UPROPERTY(BlueprintReadWrite)
    bool SnowPlayers{};

    UPROPERTY(BlueprintReadWrite)
    bool ProductionSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool RailSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool OtherSnow{};

    UPROPERTY(BlueprintReadWrite)
    float SnowTexture{};

    UPROPERTY(BlueprintReadWrite)
    bool RealSnowTexture{};

    UPROPERTY(BlueprintReadWrite)
    bool FlatSnow{};

    UPROPERTY(BlueprintReadWrite)
    bool SkyHide{};

    UPROPERTY(BlueprintReadWrite)
    float SkyGrain{};

    UPROPERTY(BlueprintReadWrite)
    float SkyHigh{};

    UPROPERTY(BlueprintReadWrite)
    float SkyHistoryRange{};

    UPROPERTY(BlueprintReadWrite)
    float SkyPatch{};

    UPROPERTY(BlueprintReadWrite)
    bool Footprints{};

    UPROPERTY(BlueprintReadWrite)
    bool WarmMachines{};

    UPROPERTY(BlueprintReadWrite)
    bool PatternsClear{};

    UPROPERTY(BlueprintReadWrite)
    bool Snowfall{};

    UPROPERTY(BlueprintReadWrite)
    float SnowAmount{};

    UPROPERTY(BlueprintReadWrite)
    bool SnowDrift{};

    UPROPERTY(BlueprintReadWrite)
    float DriftAmount{};

    UPROPERTY(BlueprintReadWrite)
    bool SnowfallCover{};

    UPROPERTY(BlueprintReadWrite)
    bool MuteRain{};

    UPROPERTY(BlueprintReadWrite)
    bool WeatherVariety{};

    UPROPERTY(BlueprintReadWrite)
    float WeatherSpeed{};

    UPROPERTY(BlueprintReadWrite)
    bool StrongerWind{};

    UPROPERTY(BlueprintReadWrite)
    float WindBoost{};

    UPROPERTY(BlueprintReadWrite)
    float AuroraBoost{};

    UPROPERTY(BlueprintReadWrite)
    bool AltitudeFog{};

    UPROPERTY(BlueprintReadWrite)
    float FogNear{};

    UPROPERTY(BlueprintReadWrite)
    bool FogCorrection{};

    UPROPERTY(BlueprintReadWrite)
    float FogBrightness{};

    UPROPERTY(BlueprintReadWrite)
    float FootprintSeconds{};

    /* Retrieves active configuration value and returns object of this struct containing it */
    static FWinterFactory_ConfigurationStruct GetActiveConfig(UObject* WorldContext) {
        FWinterFactory_ConfigurationStruct ConfigStruct{};
        FConfigId ConfigId{"WinterFactory", ""};
        if (const UWorld* World = GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull)) {
            UConfigManager* ConfigManager = World->GetGameInstance()->GetSubsystem<UConfigManager>();
            ConfigManager->FillConfigurationStruct(ConfigId, FDynamicStructInfo{FWinterFactory_ConfigurationStruct::StaticStruct(), &ConfigStruct});
        }
        return ConfigStruct;
    }
};

