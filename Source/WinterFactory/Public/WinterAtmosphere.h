#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Engine/EngineBaseTypes.h"
#include "WinterSettings.h"

class APostProcessVolume;
class UMaterialInterface;
class UWorld;
class UExponentialHeightFogComponent;
class UMaterialParameterCollection;
class AFGSkySphere;
class UMaterialInstanceDynamic;
class UMaterialParameterCollectionInstance;
class UNiagaraComponent;

//overlay (far snow)
class WINTERFACTORY_API FWinterOverlay
{
public:
	//active check
	bool IsRunning() const;

	//create overlay
	void Start(UWorld& World, const FWinterSettings& Settings);

	//remove overlay
	void Stop();

private:

	TWeakObjectPtr<APostProcessVolume> Volume;

};

//height fog
class WINTERFACTORY_API FWinterFog
{
public:
	//active check
	bool IsRunning() const;

	void Start(UWorld& World, const FWinterSettings& Settings);
	void Stop();
	void Shutdown();

	//apply settings
	void Apply(const FWinterSettings& Settings);

	//weather check
	void SetWeatherScale(float Scale);
	void SetDensityScale(float Scale);

private:
	struct FTrackedFloat
	{
		float Base = 0.0f;   //game
		float Last = 0.0f;   //mod
		bool bInit = false;
	};

	struct FTrackedColor
	{
		FLinearColor Base = FLinearColor::Black;
		FLinearColor Last = FLinearColor::Black;
		bool bInit = false;
	};

	struct FMaterialValues
	{
		float Density = 0.0f;
		float Falloff = 0.0f;
		float Z = 0.0f;
		float Start = 0.0f;
		float Max = 1.0f;
		float WeatherScale = 1.0f;
		float AltitudeFog = 1.0f;
		float NearScale = 1.0f;
		FLinearColor Color = FLinearColor::Black;
	};

	//periodic check
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	//find fog component
	bool FindFog();

	//edit fog
	void DriveFog(UExponentialHeightFogComponent& Fog);

	//copy fog
	void PushToMaterial(const UExponentialHeightFogComponent& Fog);

	UMaterialParameterCollection* GetCollection();

	void RestoreFog(UExponentialHeightFogComponent& Fog);

	void Unregister();

	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UExponentialHeightFogComponent> FogComponent;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	FDelegateHandle PostTickHandle;

	FWinterSettings Current;
	float WeatherScale = 0.45f;
	float DensityScale = 1.0f;

	FTrackedFloat Density;
	FTrackedColor Color;

	FMaterialValues LastPushed;
	bool bHavePushed = false;

	//findfog repeat delay
	float FindCountdown = 0.0f;
};

struct FWinterWeatherLook
{
	//altitude fog distance scale
	float FogScale = 0.45f;

	//snow ammount
	float SnowStrength = 0.5f;

	//wind boost
	float WindScale = 1.0f;

	//scale snow drift
	float DriftScale = 1.0f;

	//fog density multiplyer
	float DensityScale = 1.0f;
};

class WINTERFACTORY_API FWinterWeather
{
public:
	//active check
	bool IsRunning() const;

	void Start(UWorld& World, const FWinterSettings& Settings);
	void Stop();

	//periodic check
	void Refresh(float DeltaSeconds);

	//current weather
	const FWinterWeatherLook& GetLook() const { return Look; }

	//return to default
	void GiveBackGameValues();

private:
	//before every tick
	void OnTickStart(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	//after every tick
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	void Unregister();

	//find sky sphere
	bool FindSkySphere();

	//find aurora
	void FindAuroraMaterials();

	void RestoreAurora();

	//weather state
	static FWinterWeatherLook LookFor(const FString& WeatherClass, bool bVariety);

	struct FAuroraMaterial
	{
		TWeakObjectPtr<UMaterialInstanceDynamic> Material;
		float Base = 0.0f;   //game
		float Last = 0.0f;   //mod
		bool bInit = false;
	};

	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<AFGSkySphere> SkySphere;

	//main menu/sky sphere
	FString WeatherName;

	FWinterWeatherLook Target;
	FWinterWeatherLook Look;
	bool bScaleInitialised = false;

	//delay after fail
	float FindCountdown = 0.0f;
	float AuroraCountdown = 0.0f;

	//settings
	float WeatherSpeed = 1.0f;
	bool bVariety = true;
	float AuroraBoostSetting = 1.0f;

	//applied
	TArray<FAuroraMaterial> AuroraMaterials;
	float AuroraFactor = 1.0f;
	bool bAuroraWeather = false;
	bool bAuroraSearched = false;

	FDelegateHandle PostTickHandle;
	FDelegateHandle TickStartHandle;
};

//snowfall
class WINTERFACTORY_API FWinterSnowfall
{
public:
	//active check
	bool IsRunning() const;

	void Start(UWorld& World, const FWinterSettings& Settings);
	void Stop();
	void Shutdown();

	//apply settings
	void Apply(const FWinterSettings& Settings);

	void SetSnowStrength(float Strength);

	void SetWeatherLook(float InWindScale, float InDriftScale);

	//periodic check
	void Refresh();

	//return to default
	void GiveBackGameValues();

private:
	struct FDrivenScalar
	{
		explicit FDrivenScalar(const TCHAR* InName) : Name(InName) {}

		FName Name;
		float Base = 0.0f;   //game
		float Last = 0.0f;   //mod
		bool bInit = false;
	};

	//after every tick
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	//before every tick
	void OnTickStart(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	UMaterialParameterCollectionInstance* GetInstance();

	void Drive(UMaterialParameterCollectionInstance& Instance, FDrivenScalar& Parameter, bool bActive, float Multiplier, float Offset) const;
	void Restore(UMaterialParameterCollectionInstance& Instance, FDrivenScalar& Parameter) const;
	void GiveBack(UMaterialParameterCollectionInstance& Instance, const FDrivenScalar& Parameter) const;

	//hide or restore rain
	void HideOrRestoreRain(bool bHide);

	UNiagaraComponent* EnsureEffect(UWorld& Owner, TWeakObjectPtr<UNiagaraComponent>& Slot, const TCHAR* SystemPath, const TCHAR* Label, bool bWanted, bool& bWarned);

	//keep snowfall + snowdrift around player
	void UpdateEffects(UWorld& Owner);

	//move snowfall outside cover
	void MeasureOpenBox(UWorld& Owner, FVector2D& OutShift, float& OutOpenShare) const;

	//rain mute
	void ApplyRainMute(bool bMute);
	void ApplyRainAudio(bool bMute);

	void Unregister();

	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TWeakObjectPtr<UNiagaraComponent> SnowfallComponent;
	TWeakObjectPtr<UNiagaraComponent> DriftComponent;
	TArray<TWeakObjectPtr<UNiagaraComponent>> HiddenRain;

	struct FMutedWeather
	{
		TWeakObjectPtr<UObject> Holder;
		TWeakObjectPtr<UObject> Event;
		TWeakObjectPtr<UObject> State;
	};
	TArray<FMutedWeather> MutedWeathers;
	bool bRainMuted = false;
	TWeakObjectPtr<UObject> RainAudio;
	bool bRainAudioSilenced = false;
	bool bMenuRainMuted = false;
	FDelegateHandle PostTickHandle;
	FDelegateHandle TickStartHandle;

	//snowfall shift
	FWinterSettings Current;
	float SnowStrength = 0.5f;
	float CoverTarget = 1.0f;
	float Cover = 1.0f;
	FVector2D BoxShiftTarget = FVector2D::ZeroVector;
	FVector2D BoxShift = FVector2D::ZeroVector;
	float WindScale = 1.0f;
	float DriftScale = 1.0f;

	FDrivenScalar Rain{TEXT("Rain")};
	FDrivenScalar WorldWetness{TEXT("WorldWetness")};
	FDrivenScalar Snow{TEXT("Snow")};
	FDrivenScalar WindStrength{TEXT("WindStrength")};
	FDrivenScalar WindSpeed{TEXT("WindSpeed")};
	FDrivenScalar WindMacroStrength{TEXT("WindMacroStrength")};
	FDrivenScalar WindMicroStrength{TEXT("WindMicroStrength")};

	int32 RefreshCount = 0;
	bool bWarnedAsset = false;
	bool bWarnedDriftAsset = false;
	bool bWarnedCollection = false;
};
