#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/SoftObjectPtr.h"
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
class UTexture;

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

	//0 = not drawn
	void SetPresence(float Value);

private:

	TWeakObjectPtr<APostProcessVolume> Volume;
	float Presence = 1.0f;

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
	//0 = game's own fog
	void SetPresence(float Value) { Presence = Value; }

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
	float Presence = 1.0f;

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

	//0 in unlisted weather
	float Presence = 1.0f;

	//falling snow, goes first
	float Falling = 1.0f;
};

class WINTERFACTORY_API FWinterWeather
{
public:
	//active check
	bool IsRunning() const;

	void Start(UWorld& World, const FWinterSettings& Settings);
	void Stop();

	//periodic check
	void Refresh();

	//called every frame
	TFunction<void(const FWinterWeatherLook&)> OnLookChanged;

	//current weather
	const FString& GetWeatherName() const { return WeatherName; }

	//winter faded out
	bool IsWinterAway() const { return bScaleInitialised && Look.Presence <= 0.0f && Look.Falling <= 0.0f && Target.Presence <= 0.0f; }

	//weather in the list, unknown counts
	static bool Allows(const FWinterSettings& Settings, const FString& WeatherClass);

	//return to default
	void GiveBackGameValues();

private:
	//before every tick
	void OnTickStart(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	//after every tick
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	void Unregister();

	//ease one frame
	void Ease(float DeltaSeconds);

	float AuroraTarget() const { return bAuroraWeather ? FMath::Max(AuroraBoostSetting, 1.0f) : 1.0f; }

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
	FWinterSettings Current;
	//jump instead of fade
	bool bSnapPresence = false;
	//ground waits for flakes
	float GroundWait = 0.0f;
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
class UStaticMeshComponent;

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

	//current weather class
	void SetWeather(const FString& WeatherClass);
	//winter on ground and in air
	void SetPresence(float Value) { Presence = Value; }
	void SetFalling(float Value) { Falling = Value; }

	void SetWeatherLook(float InWindScale, float InDriftScale);

	//periodic check
	void Refresh();

	//flake cover maps
	void SetCoverTextures(UTexture* RoofMap, UTexture* TerrainMap);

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
	//pause game's ficsmas snowfall
	void HideOrRestoreGameSnow(bool bHide);

	UNiagaraComponent* EnsureEffect(UWorld& Owner, TWeakObjectPtr<UNiagaraComponent>& Slot, const TCHAR* SystemPath, const TCHAR* Label, bool bWanted, bool& bWarned);

	//keep snowfall + snowdrift around player
	void UpdateEffects(UWorld& Owner);

	//falling snow, Side = boxes per side, 0 = none
	void UpdateSnowfall(UWorld& Owner, int32 Side);
	//every frame: place, time, wind, daylight, cover switch
	void UpdateFlakes(UWorld& Owner, const FVector& Middle, float DeltaSeconds);
	//a box's flakes at full fall, counted in copies of the mesh
	float BoxCopies(const UWorld& Owner) const;

	//rain mute
	void ApplyRainMute(bool bMute);
	void ApplyRainAudio(bool bMute);

	void Unregister();

	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TWeakObjectPtr<UNiagaraComponent> DriftComponent;
	TArray<TWeakObjectPtr<UNiagaraComponent>> HiddenRain;
	TArray<TWeakObjectPtr<UNiagaraComponent>> HiddenSnow;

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
	//kept rain sounds
	TStrongObjectPtr<UObject> RainStartSound;
	FSoftObjectPtr RainSpotSounds[3];
	bool bMenuRainMuted = false;
	FDelegateHandle PostTickHandle;
	FDelegateHandle TickStartHandle;

	FWinterSettings Current;

	//snowfall shift
	FVector2D BoxShift = FVector2D::ZeroVector;
	FVector2D BoxShiftTarget = FVector2D::ZeroVector;
	FVector LastShiftEye = FVector::ZeroVector;
	FVector2D LastShiftView = FVector2D::ZeroVector;
	FVector2D CachedOpenOffset = FVector2D::ZeroVector;
	double LastShiftSearchTime = -100.0;
	bool bShiftCacheValid = false;
	bool bCachedOpenFound = false;

	//current weather is listed
	bool bWeatherSnows = true;
	float Presence = 1.0f;
	float Falling = 1.0f;
	//also while the ground melts
	bool Falls() const { return Current.bSnowfall && (Falling > 0.0f || Presence > 0.0f); }
	uint32 MutedList = 0;    //list used for the swap
	float SnowStrength = 0.5f;
	//falling snow: copies of one mesh around the player
	TWeakObjectPtr<AActor> FlakeHolder;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> FlakeCopies;
	TStrongObjectPtr<UMaterialInstanceDynamic> Flakes;
	int32 FlakeSide = 0;
	int32 FlakePerBox = 0;
	TWeakObjectPtr<UTexture> RoofTexture;
	TWeakObjectPtr<UTexture> TerrainTexture;
	bool bWarnedFlakes = false;
	//cm the wind has carried the flakes
	double FlakeDrift = 0.0;
	double FlakeTime = 0.0;
	//the drift under a roof (0 = covered)
	float DriftCoverTarget = 1.0f;
	float DriftCover = 1.0f;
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
	//what the effects were last told
	FLinearColor LastDriftColor = FLinearColor(-1.0f, -1.0f, -1.0f, -1.0f);
	float LastDriftWind = -1.0e9f;
	bool bWarnedDriftAsset = false;
	bool bWarnedCollection = false;
};
