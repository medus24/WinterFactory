#include "WinterAtmosphere.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "UObject/UObjectHash.h"
#include "EngineUtils.h"
#include "Components/MeshComponent.h"
#include "FGSkySphere.h"
#include "FGWeatherReaction.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UnrealType.h"
#include "Components/SceneComponent.h"
#include "CollisionQueryParams.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/DefaultPawn.h"
#include "UObject/StructOnScope.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "WinterCore.h"

namespace
{
	const TCHAR* const OverlayMaterialPath = WinterGame::ModFogMaterial;
}

bool FWinterOverlay::IsRunning() const
{
	return Volume.IsValid();
}

//create overlay
void FWinterOverlay::Start(UWorld& World, const FWinterSettings& /*Settings*/)
{
	if (IsRunning())
	{
		return;
	}

	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, OverlayMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Material)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("overlay material '%s' could not be loaded"), OverlayMaterialPath);
		return;
	}

	APostProcessVolume* NewVolume = World.SpawnActorDeferred<APostProcessVolume>(
		APostProcessVolume::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!NewVolume)
	{
		UE_LOG(LogWinterFactory, Error, TEXT("could not spawn the postprocess volume for the altitude fog"));
		return;
	}

	NewVolume->bUnbound = true;
	NewVolume->bEnabled = true;
	NewVolume->BlendWeight = 1.0f;
	NewVolume->BlendRadius = 0.0f;
	NewVolume->Priority = 10000.0f;
	NewVolume->SetActorTickEnabled(false);
	NewVolume->Settings.AddBlendable(Material, 1.0f);
	NewVolume->FinishSpawning(FTransform::Identity);

	Volume = NewVolume;
}

//remove overlay
void FWinterOverlay::Stop()
{
	if (APostProcessVolume* ActiveVolume = Volume.Get())
	{
		if (IsValid(ActiveVolume))
		{
			ActiveVolume->Destroy();
		}
	}

	Volume.Reset();
}

namespace
{
	const TCHAR* const CollectionPath = WinterGame::ModCollection;

	constexpr float DensityReference = 0.015f;
	constexpr float DensityMultiplier = 1.2f;
	constexpr float DensityWeatherExponent = 0.5f;

	//lessen air tint in biomes
	const FLinearColor NeutralTint(0.96f, 1.00f, 1.06f, 1.0f);

	//find fog fail delay
	constexpr float FindIntervalSeconds = 2.0f;

	//round to other value
	bool SameValue(const float A, const float B)
	{
		return FMath::Abs(A - B) <= 1e-7f + 1e-5f * FMath::Max(FMath::Abs(A), FMath::Abs(B));
	}

	bool SameColor(const FLinearColor& A, const FLinearColor& B)
	{
		return A.Equals(B, 1e-7f);
	}

	bool SameForMaterial(const float A, const float B)
	{
		return FMath::Abs(A - B) <= 0.0005f * FMath::Max(FMath::Abs(A), FMath::Abs(B)) + 0.000001f;
	}

	float LumaOf(const FLinearColor& C)
	{
		return C.R * 0.299f + C.G * 0.587f + C.B * 0.114f;
	}

	//biome tint
	FLinearColor CorrectedColor(const FLinearColor& Game, const float Keep, const float Brightness)
	{
		const float Luma = LumaOf(Game) * Brightness;
		const float K = FMath::Clamp(Keep, 0.0f, 1.0f);
		return FLinearColor(
			FMath::Lerp(NeutralTint.R * Luma, Game.R, K),
			FMath::Lerp(NeutralTint.G * Luma, Game.G, K),
			FMath::Lerp(NeutralTint.B * Luma, Game.B, K),
			Game.A);
	}

	//flatten fog density
	float CompressedDensity(const float Game)
	{
		return DensityMultiplier * DensityReference * FMath::Pow(FMath::Max(Game, 1e-5f) / DensityReference, DensityWeatherExponent);
	}
}

bool FWinterFog::IsRunning() const
{
	return World.IsValid();
}

//start
void FWinterFog::Start(UWorld& InWorld, const FWinterSettings& Settings)
{
	if (IsRunning())
	{
		Apply(Settings);
		return;
	}

	World = &InWorld;
	Current = Settings;
	FindCountdown = 0.0f;
	bHavePushed = false;
	Density = FTrackedFloat();
	Color = FTrackedColor();

	PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWinterFog::OnPostActorTick);
}

//apply settings
void FWinterFog::Apply(const FWinterSettings& Settings)
{
	if (!IsRunning())
	{
		return;
	}

	Current = Settings;
	bHavePushed = false;
}

void FWinterFog::SetWeatherScale(const float Scale)
{
	WeatherScale = Scale;
}

void FWinterFog::SetDensityScale(const float Scale)
{
	DensityScale = Scale;
}

//stop + return to default
void FWinterFog::Stop()
{
	Unregister();

	UExponentialHeightFogComponent* Fog = FogComponent.Get();
	if (Fog && IsValid(Fog))
	{
		RestoreFog(*Fog);
	}

	Shutdown();
}

//stop, world is going away
void FWinterFog::Shutdown()
{
	Unregister();
	World.Reset();
	FogComponent.Reset();
	Collection.Reset();
	bHavePushed = false;
	Density = FTrackedFloat();
	Color = FTrackedColor();
}

void FWinterFog::Unregister()
{
	if (PostTickHandle.IsValid())
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
		PostTickHandle.Reset();
	}
}

//return to default
void FWinterFog::RestoreFog(UExponentialHeightFogComponent& Fog)
{
	if (Density.bInit && !SameValue(Fog.FogDensity, Density.Base))
	{
		Fog.SetFogDensity(Density.Base);
	}
	if (Color.bInit && !SameColor(Fog.FogInscatteringLuminance, Color.Base))
	{
		Fog.SetFogInscatteringColor(Color.Base);
	}
}

//after every tick
void FWinterFog::OnPostActorTick(UWorld* TickedWorld, ELevelTick /*TickType*/, const float DeltaSeconds)
{
	UWorld* Owner = World.Get();
	if (!Owner || TickedWorld != Owner || !Owner->HasBegunPlay())
	{
		return;
	}

	UExponentialHeightFogComponent* Fog = FogComponent.Get();
	if (!Fog || !IsValid(Fog) || Fog->GetWorld() != Owner)
	{
		FogComponent.Reset();
		Density = FTrackedFloat();
		Color = FTrackedColor();

		//look again after a delay
		FindCountdown -= DeltaSeconds;
		if (FindCountdown > 0.0f)
		{
			return;
		}
		FindCountdown = FindIntervalSeconds;
		if (!FindFog())
		{
			return;
		}
		Fog = FogComponent.Get();
	}

	DriveFog(*Fog);
	PushToMaterial(*Fog);
}

//find fog component
bool FWinterFog::FindFog()
{
	UWorld* Owner = World.Get();
	if (!Owner)
	{
		return false;
	}

	UExponentialHeightFogComponent* First = nullptr;
	ForEachObjectOfClass(UExponentialHeightFogComponent::StaticClass(), [&](UObject* Object)
	{
		UExponentialHeightFogComponent* Candidate = Cast<UExponentialHeightFogComponent>(Object);
		if (!Candidate || !IsValid(Candidate) || Candidate->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || !Candidate->IsRegistered() || Candidate->GetWorld() != Owner)
		{
			return;
		}

		if (!First)
		{
			First = Candidate;
		}
	}, true);

	if (!First)
	{
		return false;
	}

	FogComponent = First;
	Density = FTrackedFloat();
	Color = FTrackedColor();
	return true;
}

UMaterialParameterCollection* FWinterFog::GetCollection()
{
	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, CollectionPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("'%s' could not be loaded"), CollectionPath);
			return nullptr;
		}
		Collection = Asset;
	}
	return Asset;
}

//edit fog
void FWinterFog::DriveFog(UExponentialHeightFogComponent& Fog)
{
	const bool bActive = Current.bFogCorrection;

	//density, remember game value
	if (!Density.bInit || !SameValue(Fog.FogDensity, Density.Last))
	{
		Density.Base = Fog.FogDensity;
		Density.bInit = true;
	}
	const float WantedDensity = bActive ? CompressedDensity(Density.Base) * DensityScale : Density.Base;
	if (!SameValue(Fog.FogDensity, WantedDensity))
	{
		Fog.SetFogDensity(WantedDensity);
	}
	Density.Last = WantedDensity;

	//color
	if (!Color.bInit || !SameColor(Fog.FogInscatteringLuminance, Color.Last))
	{
		Color.Base = Fog.FogInscatteringLuminance;
		Color.bInit = true;
	}
	const FLinearColor WantedColor = bActive ? CorrectedColor(Color.Base, Current.FogColorKeep, Current.FogBrightness) : Color.Base;
	if (!SameColor(Fog.FogInscatteringLuminance, WantedColor))
	{
		Fog.SetFogInscatteringColor(WantedColor);
	}
	Color.Last = WantedColor;
}

//fog values to material
void FWinterFog::PushToMaterial(const UExponentialHeightFogComponent& Fog)
{
	UWorld* Owner = World.Get();
	UMaterialParameterCollection* Asset = Owner ? GetCollection() : nullptr;
	UMaterialParameterCollectionInstance* Instance = Asset ? Owner->GetParameterCollectionInstance(Asset) : nullptr;
	if (!Instance)
	{
		return;
	}

	FMaterialValues Now;
	Now.Density = Fog.FogDensity;
	Now.Falloff = Fog.FogHeightFalloff;
	Now.Z = Fog.GetComponentLocation().Z;
	Now.Start = Fog.StartDistance;
	Now.Max = Fog.FogMaxOpacity;
	Now.Color = Fog.FogInscatteringLuminance;
	Now.WeatherScale = WeatherScale;
	Now.AltitudeFog = Current.bAltitudeFog ? 1.0f : 0.0f;
	Now.NearScale = Current.FogNear;

	//only write changes
	const auto WriteScalar = [&](const TCHAR* Name, const float Value, const float Previous)
	{
		if (!bHavePushed || !SameForMaterial(Value, Previous))
		{
			Instance->SetScalarParameterValue(FName(Name), Value);
		}
	};

	WriteScalar(TEXT("FogDensity"), Now.Density, LastPushed.Density);
	WriteScalar(TEXT("FogFalloff"), Now.Falloff, LastPushed.Falloff);
	WriteScalar(TEXT("FogZ"), Now.Z, LastPushed.Z);
	WriteScalar(TEXT("FogStart"), Now.Start, LastPushed.Start);
	WriteScalar(TEXT("FogMax"), Now.Max, LastPushed.Max);
	WriteScalar(TEXT("BaseFogScale"), Now.WeatherScale, LastPushed.WeatherScale);
	WriteScalar(TEXT("AltitudeFogAmount"), Now.AltitudeFog, LastPushed.AltitudeFog);
	WriteScalar(TEXT("AltitudeFogNearScale"), Now.NearScale, LastPushed.NearScale);

	if (!bHavePushed
		|| !SameForMaterial(Now.Color.R, LastPushed.Color.R) || !SameForMaterial(Now.Color.G, LastPushed.Color.G) || !SameForMaterial(Now.Color.B, LastPushed.Color.B))
	{
		Instance->SetVectorParameterValue(FName(TEXT("FogColor")), Now.Color);
	}

	LastPushed = Now;
	bHavePushed = true;
}

namespace
{
	//gradual change time
	constexpr float EaseSeconds = 10.0f;

	//fade snowfall
	constexpr float SnowEaseSeconds = 20.0f;

	//find sky sphere fail delay
	constexpr float WeatherFindIntervalSeconds = 5.0f;

	//aurora brightness
	const FName AuroraParameter(WinterGame::AuroraParameter);
}

bool FWinterWeather::IsRunning() const
{
	return World.IsValid();
}

//start / apply settings
void FWinterWeather::Start(UWorld& InWorld, const FWinterSettings& Settings)
{
	WeatherSpeed = Settings.WeatherSpeed;
	bVariety = Settings.bWeatherVariety;
	AuroraBoostSetting = Settings.AuroraBoost;
	if (IsRunning())
	{
		return;
	}

	World = &InWorld;
	SkySphere.Reset();
	WeatherName.Reset();
	AuroraMaterials.Reset();
	FindCountdown = 0.0f;
	AuroraCountdown = 0.0f;
	bScaleInitialised = false;
	bAuroraSearched = false;
	AuroraFactor = 1.0f;

	PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWinterWeather::OnPostActorTick);
	TickStartHandle = FWorldDelegates::OnWorldTickStart.AddRaw(this, &FWinterWeather::OnTickStart);
}

void FWinterWeather::Stop()
{
	Unregister();
	RestoreAurora();
	World.Reset();
	SkySphere.Reset();
	WeatherName.Reset();
	bScaleInitialised = false;
}

void FWinterWeather::Unregister()
{
	if (PostTickHandle.IsValid())
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
		PostTickHandle.Reset();
	}
	if (TickStartHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickStart.Remove(TickStartHandle);
		TickStartHandle.Reset();
	}
}

//periodic check
void FWinterWeather::Refresh(const float DeltaSeconds)
{
	if (!IsRunning())
	{
		return;
	}

	AFGSkySphere* Sky = SkySphere.Get();

	//no sky sphere yet
	if (!Sky || !IsValid(Sky))
	{
		SkySphere.Reset();
		WeatherName.Reset();
		bAuroraWeather = false;
		AuroraMaterials.Reset();
		Target = LookFor(WeatherName, bVariety);

		FindCountdown -= DeltaSeconds;
		if (FindCountdown <= 0.0f)
		{
			FindCountdown = WeatherFindIntervalSeconds;
			FindSkySphere();
		}
		Sky = SkySphere.Get();
	}

	//current weather
	if (Sky)
	{
		if (const AFGWeatherReaction* Weather = Sky->CurrentWeatherReaction.Get())
		{
			const FString Name = Weather->GetClass()->GetName();
			if (Name != WeatherName)
			{
				WeatherName = Name;
				bAuroraWeather = Name.Contains(TEXT("aurora"), ESearchCase::IgnoreCase);
			}
		}
		Target = LookFor(WeatherName, bVariety);

		AuroraCountdown -= DeltaSeconds;
		AuroraMaterials.RemoveAll([](const FAuroraMaterial& Entry) { return !Entry.Material.IsValid(); });
		if (AuroraMaterials.IsEmpty() && AuroraCountdown <= 0.0f && (!bAuroraSearched || bAuroraWeather))
		{
			AuroraCountdown = WeatherFindIntervalSeconds;
			FindAuroraMaterials();
		}
	}

	//ease towards target
	const float TargetAurora = bAuroraWeather ? FMath::Max(AuroraBoostSetting, 1.0f) : 1.0f;
	if (!bScaleInitialised)
	{
		Look = Target;
		AuroraFactor = TargetAurora;
		bScaleInitialised = true;
	}
	else
	{
		const float Delta = FMath::Max(DeltaSeconds, 0.0f);
		const float Alpha = 1.0f - FMath::Exp(-Delta / EaseSeconds);
		Look.FogScale = FMath::Exp(FMath::Lerp(FMath::Loge(Look.FogScale), FMath::Loge(Target.FogScale), Alpha));
		Look.WindScale = FMath::Lerp(Look.WindScale, Target.WindScale, Alpha);
		Look.DriftScale = FMath::Lerp(Look.DriftScale, Target.DriftScale, Alpha);
		Look.DensityScale = FMath::Lerp(Look.DensityScale, Target.DensityScale, Alpha);
		AuroraFactor = FMath::Lerp(AuroraFactor, TargetAurora, Alpha);

		const float SnowAlpha = 1.0f - FMath::Exp(-Delta / SnowEaseSeconds);
		Look.SnowStrength = FMath::Lerp(Look.SnowStrength, Target.SnowStrength, SnowAlpha);
	}
}

//find sky sphere
bool FWinterWeather::FindSkySphere()
{
	UWorld* Owner = World.Get();
	if (!Owner)
	{
		return false;
	}

	for (TActorIterator<AFGSkySphere> It(Owner); It; ++It)
	{
		SkySphere = *It;
		bAuroraSearched = false;
		AuroraMaterials.Reset();
		return true;
	}
	return false;
}

//fog, snow, wind, drift, density
FWinterWeatherLook FWinterWeather::LookFor(const FString& WeatherClass, const bool bVariety)
{
	FWinterWeatherLook Look;
	const auto Make = [&Look](const float Fog, const float Snow, const float Wind, const float Drift, const float Density)
	{
		Look.FogScale = Fog;
		Look.SnowStrength = Snow;
		Look.WindScale = Wind;
		Look.DriftScale = Drift;
		Look.DensityScale = Density;
	};

	if (WeatherClass.Contains(TEXT("Thunder")))            { Make(3.00f, 9.0f, 2.00f, 2.5f, 1.80f); }   // the storm: a whiteout
	else if (WeatherClass.Contains(TEXT("Rain_Heavy")))    { Make(2.20f, 6.5f, 1.50f, 1.8f, 1.40f); }   // heavy snowfall
	else if (WeatherClass.Contains(TEXT("Rain_Medium")))   { Make(1.50f, 4.5f, 1.25f, 1.3f, 1.15f); }
	else if (WeatherClass.Contains(TEXT("Rain_Light")))    { Make(1.00f, 3.0f, 1.00f, 1.0f, 1.00f); }
	else if (WeatherClass.Contains(TEXT("Overcast")))      { Make(0.80f, 2.0f, 0.80f, 0.6f, 1.10f); }   // heavy grey sky, still air
	else if (WeatherClass.Contains(TEXT("Windy_Strong")))  { Make(0.60f, 2.5f, 2.20f, 3.0f, 1.00f); }   // blowing snow
	else if (WeatherClass.Contains(TEXT("Windy_Medium")))  { Make(0.60f, 2.5f, 1.70f, 2.0f, 1.00f); }
	else if (WeatherClass.Contains(TEXT("Windy")))         { Make(0.60f, 2.5f, 1.30f, 1.4f, 1.00f); }
	else if (WeatherClass.Contains(TEXT("Default")))       { Make(0.55f, 1.0f, 1.00f, 1.0f, 1.00f); }
	else if (WeatherClass.Contains(TEXT("Clear")) || WeatherClass.Contains(TEXT("Rainbow"))) { Make(0.45f, 0.5f, 0.60f, 0.5f, 0.85f); }   // calm flurries, crisp air (also the aurora and the rainbows)
	else                                                   { Make(0.45f, 1.0f, 1.00f, 1.0f, 1.00f); }   // anything unknown (also the main menu)

	if (!bVariety)
	{
		Look.WindScale = 1.0f;
		Look.DriftScale = 1.0f;
		Look.DensityScale = 1.0f;
	}
	return Look;
}

//find aurora
void FWinterWeather::FindAuroraMaterials()
{
	AFGSkySphere* Sky = SkySphere.Get();
	if (!Sky)
	{
		return;
	}

	bAuroraSearched = true;
	TInlineComponentArray<UMeshComponent*> Meshes;
	Sky->GetComponents(Meshes);
	for (UMeshComponent* Mesh : Meshes)
	{
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot));
			float Value = 0.0f;
			if (Material && Material->GetScalarParameterValue(FHashedMaterialParameterInfo(AuroraParameter), Value))
			{
				bool bKnown = false;
				for (const FAuroraMaterial& Entry : AuroraMaterials)
				{
					bKnown |= Entry.Material.Get() == Material;
				}
				if (!bKnown)
				{
					FAuroraMaterial Entry;
					Entry.Material = Material;
					AuroraMaterials.Add(Entry);
				}
			}
		}
	}
}

//return to default
void FWinterWeather::RestoreAurora()
{
	for (FAuroraMaterial& Entry : AuroraMaterials)
	{
		UMaterialInstanceDynamic* Material = Entry.Material.Get();
		if (Material && Entry.bInit)
		{
			float Value = 0.0f;
			if (Material->GetScalarParameterValue(FHashedMaterialParameterInfo(AuroraParameter), Value) && !SameValue(Value, Entry.Base))
			{
				Material->SetScalarParameterValue(AuroraParameter, Entry.Base);
			}
		}
	}
	AuroraMaterials.Reset();
}

void FWinterWeather::GiveBackGameValues()
{
	for (FAuroraMaterial& Entry : AuroraMaterials)
	{
		UMaterialInstanceDynamic* Material = Entry.Material.Get();
		float Value = 0.0f;
		if (Material && Entry.bInit && Material->GetScalarParameterValue(FHashedMaterialParameterInfo(AuroraParameter), Value) && SameValue(Value, Entry.Last) && !SameValue(Value, Entry.Base))
		{
			Material->SetScalarParameterValue(AuroraParameter, Entry.Base);
		}
	}
}

void FWinterWeather::OnTickStart(UWorld* TickedWorld, ELevelTick /*TickType*/, float /*DeltaSeconds*/)
{
	if (TickedWorld && TickedWorld == World.Get() && TickedWorld->HasBegunPlay())
	{
		GiveBackGameValues();
	}
}

//after every tick
void FWinterWeather::OnPostActorTick(UWorld* TickedWorld, ELevelTick /*TickType*/, const float DeltaSeconds)
{
	UWorld* Owner = World.Get();
	if (!Owner || TickedWorld != Owner || !Owner->HasBegunPlay() || DeltaSeconds <= 0.0f)
	{
		return;
	}

	AFGSkySphere* Sky = SkySphere.Get();
	if (!Sky || !IsValid(Sky))
	{
		return;
	}

	//aurora brightness
	for (FAuroraMaterial& Entry : AuroraMaterials)
	{
		UMaterialInstanceDynamic* Material = Entry.Material.Get();
		float Value = 0.0f;
		if (!Material || !Material->GetScalarParameterValue(FHashedMaterialParameterInfo(AuroraParameter), Value))
		{
			continue;
		}
		if (!Entry.bInit || !SameValue(Value, Entry.Last))
		{
			Entry.Base = Value;
			Entry.bInit = true;
		}
		const float Wanted = Entry.Base * AuroraFactor;
		if (!SameValue(Value, Wanted))
		{
			Material->SetScalarParameterValue(AuroraParameter, Wanted);
		}
		Entry.Last = Wanted;
	}

	if (WeatherSpeed <= 1.001f)
	{
		return;
	}

	//host only
	if (!Sky->HasAuthority())
	{
		return;
	}

	const double Remaining = Sky->mTimeUntilNextWeatherState;
	if (Remaining <= 0.0)
	{
		return;
	}
	//weather change speed edit
	Sky->mTimeUntilNextWeatherState = static_cast<float>(FMath::Max(0.0, Remaining - static_cast<double>(DeltaSeconds) * (WeatherSpeed - 1.0)));
}

namespace
{
	//current weather condition
	const TCHAR* const WeatherCollectionPath = WinterGame::WeatherCollection;

	//ficsmas snowfall effect
	const TCHAR* const SnowfallSystemPath = WinterGame::SnowfallSystem;
	const TCHAR* const RainSystemName = WinterGame::RainSystemName;

	//desert drift
	const TCHAR* const DriftSystemPath = WinterGame::DriftSystem;

	//change drift to cold white
	const FLinearColor DriftColor(0.95f, 0.97f, 1.0f, 1.0f);

	//snowfall roof ray length
	constexpr float CoverRayLength = 8000.0f;

	//grid of test points around player
	constexpr float CoverGridStepCm = 400.0f;
	constexpr int32 CoverGridSteps = 6;

	//max box shift
	constexpr float BoxHalfCm = 500.0f;
	constexpr float BoxMaxShiftCm = 2000.0f;

	//box move speed
	constexpr float BoxMoveSpeedCmPerSec = 1000.0f;

	//vertical limit
	constexpr float CoverOpenLow = 0.15f;
	constexpr float CoverOpenHigh = 0.75f;

	//cover delay
	constexpr float CoverFallSpeed = 2.0f;
	constexpr float CoverRiseSpeed = 1.2f;
	constexpr float CoverHideBelow = 0.02f;
}

bool FWinterSnowfall::IsRunning() const
{
	return World.IsValid();
}

//start
void FWinterSnowfall::Start(UWorld& InWorld, const FWinterSettings& Settings)
{
	if (IsRunning())
	{
		Apply(Settings);
		return;
	}

	World = &InWorld;
	Current = Settings;
	RefreshCount = 0;
	Cover = CoverTarget = 1.0f;
	BoxShift = BoxShiftTarget = FVector2D::ZeroVector;
	for (FDrivenScalar* Parameter : {&Rain, &WorldWetness, &Snow, &WindStrength, &WindSpeed, &WindMacroStrength, &WindMicroStrength})
	{
		Parameter->bInit = false;
	}

	PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWinterSnowfall::OnPostActorTick);
	TickStartHandle = FWorldDelegates::OnWorldTickStart.AddRaw(this, &FWinterSnowfall::OnTickStart);
}

//apply settings
void FWinterSnowfall::Apply(const FWinterSettings& Settings)
{
	if (!IsRunning())
	{
		return;
	}

	Current = Settings;
}

void FWinterSnowfall::SetSnowStrength(const float Strength)
{
	SnowStrength = Strength;
}

void FWinterSnowfall::SetWeatherLook(const float InWindScale, const float InDriftScale)
{
	WindScale = InWindScale;
	DriftScale = InDriftScale;
}

//stop + return to default
void FWinterSnowfall::Stop()
{
	Unregister();

	ApplyRainMute(false);
	ApplyRainAudio(false);

	if (UWorld* Owner = World.Get())
	{
		HideOrRestoreRain(false);

		for (TWeakObjectPtr<UNiagaraComponent>* Slot : {&SnowfallComponent, &DriftComponent})
		{
			UNiagaraComponent* Component = Slot->Get();
			if (Component && IsValid(Component))
			{
				Component->DestroyComponent();
			}
		}

		if (UMaterialParameterCollectionInstance* Instance = GetInstance())
		{
			for (FDrivenScalar* Parameter : {&Rain, &WorldWetness, &Snow, &WindStrength, &WindSpeed, &WindMacroStrength, &WindMicroStrength})
			{
				Restore(*Instance, *Parameter);
			}
		}
	}

	Shutdown();
}

void FWinterSnowfall::Shutdown()
{
	Unregister();
	World.Reset();
	Collection.Reset();
	SnowfallComponent.Reset();
	DriftComponent.Reset();
	HiddenRain.Reset();
}

void FWinterSnowfall::Unregister()
{
	if (PostTickHandle.IsValid())
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
		PostTickHandle.Reset();
	}
	if (TickStartHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickStart.Remove(TickStartHandle);
		TickStartHandle.Reset();
	}
}

//game weather collection
UMaterialParameterCollectionInstance* FWinterSnowfall::GetInstance()
{
	UWorld* Owner = World.Get();
	if (!Owner)
	{
		return nullptr;
	}

	UMaterialParameterCollection* Asset = Collection.Get();
	if (!Asset)
	{
		Asset = LoadObject<UMaterialParameterCollection>(nullptr, WeatherCollectionPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Asset)
		{
			if (!bWarnedCollection)
			{
				bWarnedCollection = true;
				UE_LOG(LogWinterFactory, Warning, TEXT("'%s' could not be loaded"), WeatherCollectionPath);
			}
			return nullptr;
		}
		Collection = Asset;
	}
	return Owner->GetParameterCollectionInstance(Asset);
}

//change a game value, remember the original
void FWinterSnowfall::Drive(UMaterialParameterCollectionInstance& Instance, FDrivenScalar& Parameter, const bool bActive, const float Multiplier, const float Offset) const
{
	float Value = 0.0f;
	if (!Instance.GetScalarParameterValue(Parameter.Name, Value))
	{
		return;
	}

	if (!Parameter.bInit || !SameValue(Value, Parameter.Last))
	{
		Parameter.Base = Value;
		Parameter.bInit = true;
	}

	const float Target = bActive ? Parameter.Base * Multiplier + Offset : Parameter.Base;
	if (!SameValue(Value, Target))
	{
		Instance.SetScalarParameterValue(Parameter.Name, Target);
	}
	Parameter.Last = Target;
}

//return to default
void FWinterSnowfall::Restore(UMaterialParameterCollectionInstance& Instance, FDrivenScalar& Parameter) const
{
	float Value = 0.0f;
	if (Parameter.bInit && Instance.GetScalarParameterValue(Parameter.Name, Value) && !SameValue(Value, Parameter.Base))
	{
		Instance.SetScalarParameterValue(Parameter.Name, Parameter.Base);
	}
	Parameter.bInit = false;
}

//only if still our value
void FWinterSnowfall::GiveBack(UMaterialParameterCollectionInstance& Instance, const FDrivenScalar& Parameter) const
{
	float Value = 0.0f;
	if (Parameter.bInit && Instance.GetScalarParameterValue(Parameter.Name, Value) && SameValue(Value, Parameter.Last) && !SameValue(Value, Parameter.Base))
	{
		Instance.SetScalarParameterValue(Parameter.Name, Parameter.Base);
	}
}

//main menu check
static bool IsMenuWorld(const UWorld& World)
{
	const APlayerController* Controller = World.GetFirstPlayerController();
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	return Pawn && Pawn->IsA<ADefaultPawn>();
}

//menu snow
static constexpr float MenuSnowStrength = 9.0f;

//menu rain sound
static void SetRainLoudness(const float Value)
{
	UClass* Library = FindObject<UClass>(nullptr, WinterGame::AudioLibraryClass);
	UFunction* Function = Library ? Library->FindFunctionByName(FName(WinterGame::SetParameterFunction)) : nullptr;
	UObject* Parameter = LoadObject<UObject>(nullptr, WinterGame::RainLoudnessParameter, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Function || !Parameter)
	{
		return;
	}
	FStructOnScope Arguments(Function);
	uint8* Memory = Arguments.GetStructMemory();
	FObjectPropertyBase* Which = FindFProperty<FObjectPropertyBase>(Function, TEXT("RTPCValue"));
	FFloatProperty* To = FindFProperty<FFloatProperty>(Function, TEXT("Value"));
	if (!Which || !To || !Parameter->IsA(Which->PropertyClass))
	{
		return;
	}
	Which->SetObjectPropertyValue_InContainer(Memory, Parameter);
	To->SetPropertyValue_InContainer(Memory, Value);
	Library->GetDefaultObject()->ProcessEvent(Function, Memory);
}

void FWinterSnowfall::GiveBackGameValues()
{
	if (UMaterialParameterCollectionInstance* Instance = IsRunning() ? GetInstance() : nullptr)
	{
		for (const FDrivenScalar* Parameter : {&WindStrength, &WindSpeed})
		{
			GiveBack(*Instance, *Parameter);
		}
	}
}

void FWinterSnowfall::OnTickStart(UWorld* TickedWorld, ELevelTick /*TickType*/, float /*DeltaSeconds*/)
{
	if (TickedWorld && TickedWorld == World.Get() && TickedWorld->HasBegunPlay())
	{
		GiveBackGameValues();
	}
}

//after every tick
void FWinterSnowfall::OnPostActorTick(UWorld* TickedWorld, ELevelTick /*TickType*/, const float DeltaSeconds)
{
	UWorld* Owner = World.Get();
	if (!Owner || TickedWorld != Owner || !Owner->HasBegunPlay())
	{
		return;
	}

	//smooth cover + box shift
	Cover = FMath::FInterpTo(Cover, CoverTarget, DeltaSeconds, CoverTarget < Cover ? CoverFallSpeed : CoverRiseSpeed);

	BoxShift = FMath::Vector2DInterpConstantTo(BoxShift, BoxShiftTarget, DeltaSeconds, BoxMoveSpeedCmPerSec);
	const APlayerController* Controller = Owner->GetFirstPlayerController();
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (const USceneComponent* Root = Pawn ? Pawn->GetRootComponent() : nullptr)
	{
		const bool bMenu = IsMenuWorld(*Owner) && Controller->PlayerCameraManager;
		//menu exception
		const FVector Centre = bMenu ? Controller->PlayerCameraManager->GetCameraLocation() + Controller->PlayerCameraManager->GetCameraRotation().Vector() * (BoxHalfCm * Current.SnowSize)
			: Root->GetComponentLocation();
		const auto Place = [](UNiagaraComponent& Effect, const FVector& Where)
		{
			if (!Effect.IsUsingAbsoluteLocation())
			{
				Effect.SetUsingAbsoluteLocation(true);
				Effect.SetUsingAbsoluteRotation(true);
				Effect.SetWorldRotation(FRotator::ZeroRotator);
			}
			Effect.SetWorldLocation(Where);
		};
		UNiagaraComponent* Snowfall = SnowfallComponent.Get();
		if (Snowfall && IsValid(Snowfall))
		{
			Place(*Snowfall, Centre + FVector(BoxShift.X, BoxShift.Y, 0.0));
		}

		UNiagaraComponent* Drift = DriftComponent.Get();
		if (bMenu && Drift && IsValid(Drift))
		{
			Place(*Drift, Centre);
		}
	}

	//weather values
	UMaterialParameterCollectionInstance* Instance = GetInstance();
	if (!Instance)
	{
		return;
	}

	const bool bSnow = Current.bSnowfall;
	const bool bWind = Current.bStrongerWind;
	const float Boost = Current.WindBoost * WindScale;

	//snow instead of rain
	Drive(*Instance, Rain, bSnow, 0.0f, 0.0f);
	Drive(*Instance, WorldWetness, bSnow, 0.0f, 0.0f);
	const float Strength = IsMenuWorld(*Owner) ? MenuSnowStrength : SnowStrength;
	Drive(*Instance, Snow, bSnow, 0.0f, FMath::Max(Strength * Current.SnowAmount, Current.SnowMin) * Cover);

	//more wind
	Drive(*Instance, WindStrength, bWind, Boost, 0.0f);
	Drive(*Instance, WindSpeed, bWind, Boost, 0.0f);
	Drive(*Instance, WindMacroStrength, bWind, Boost, 0.0f);
	Drive(*Instance, WindMicroStrength, bWind, Boost, 0.0f);
}

//periodic check
void FWinterSnowfall::Refresh()
{
	UWorld* Owner = World.Get();
	if (!Owner)
	{
		return;
	}
	++RefreshCount;

	const bool bWanted = Current.bSnowfall;

	//hide rain effect
	if ((RefreshCount % 4) == 1 && (!bWanted || IsMenuWorld(*Owner) || (Rain.bInit && Rain.Base > 0.001f)))
	{
		HideOrRestoreRain(bWanted);
	}

	ApplyRainMute(bWanted && Current.bMuteRain);
	ApplyRainAudio(bWanted && Current.bMuteRain);

	//menu exception
	if (IsMenuWorld(*Owner))
	{
		const bool bMute = bWanted && Current.bMuteRain;
		if (bMute || bMenuRainMuted)
		{
			SetRainLoudness(bMute ? 0.0f : WinterGame::MenuRainLoudness);
			bMenuRainMuted = bMute;
		}
	}

	//cover check
	if (bWanted && Current.bSnowfallCover)
	{
		float Open = 1.0f;
		MeasureOpenBox(*Owner, BoxShiftTarget, Open);
		CoverTarget = FMath::Clamp((Open - CoverOpenLow) / (CoverOpenHigh - CoverOpenLow), 0.0f, 1.0f);
	}
	else
	{
		CoverTarget = 1.0f;
		BoxShiftTarget = FVector2D::ZeroVector;
	}

	UpdateEffects(*Owner);
}

//hide or restore rain
void FWinterSnowfall::HideOrRestoreRain(const bool bHide)
{
	if (bHide)
	{
		HiddenRain.RemoveAll([](const TWeakObjectPtr<UNiagaraComponent>& Weak) { return !Weak.IsValid(); });

		ForEachObjectOfClass(UNiagaraComponent::StaticClass(), [this](UObject* Object)
		{
			UNiagaraComponent* Component = Cast<UNiagaraComponent>(Object);
			const UNiagaraSystem* Asset = (Component && IsValid(Component)) ? Component->GetAsset() : nullptr;
			if (Asset && Component->IsVisible() && Asset->GetName() == RainSystemName && Component->GetWorld() == World.Get())
			{
				Component->SetVisibility(false);
				HiddenRain.AddUnique(Component);
			}
		}, true);
	}
	else if (HiddenRain.Num() > 0)
	{
		for (const TWeakObjectPtr<UNiagaraComponent>& Weak : HiddenRain)
		{
			if (UNiagaraComponent* Component = Weak.Get())
			{
				Component->SetVisibility(true);
			}
		}
		HiddenRain.Reset();
	}
}

//rain audio
void FWinterSnowfall::ApplyRainAudio(const bool bMute)
{
	UWorld* Owner = World.Get();
	if (!Owner || (!bMute && !bRainAudioSilenced))
	{
		return;
	}
	UObject* System = RainAudio.Get();
	if (!System || System->GetWorld() != Owner)
	{
		System = nullptr;
		if (UClass* Class = FindObject<UClass>(nullptr, WinterGame::RainAudioClass))
		{
			ForEachObjectOfClass(Class, [&System, Owner](UObject* Object)
			{
				if (!System && !Object->HasAnyFlags(RF_ClassDefaultObject) && Object->GetWorld() == Owner)
				{
					System = Object;
				}
			});
		}
		RainAudio = System;
	}
	if (!System)
	{
		return;
	}

	//call game function by name
	const auto Call = [System](const TCHAR* Name, void* Result, const int32 Size)
	{
		UFunction* Function = System->FindFunction(FName(Name));
		if (!Function || Function->ParmsSize != Size)
		{
			return false;
		}
		System->ProcessEvent(Function, Result);
		return true;
	};
	if (bMute)
	{
		bool bActive = false;
		if (Call(WinterGame::RainAudioActiveFunction, &bActive, sizeof(bool)) && bActive && Call(WinterGame::RainAudioDisableFunction, nullptr, 0))
		{
			bRainAudioSilenced = true;
		}
		return;
	}
	if (Rain.bInit && Rain.Base > 0.001f)
	{
		Call(WinterGame::RainAudioEnableFunction, nullptr, 0);
	}
	bRainAudioSilenced = false;
}

//rain weather sounds
void FWinterSnowfall::ApplyRainMute(const bool bMute)
{
	if (bMute == bRainMuted)
	{
		MutedWeathers.RemoveAll([](const FMutedWeather& Saved) { return !Saved.Holder.IsValid(); });
		return;
	}

	const auto Find = [](UObject* Holder, const TCHAR* Name) -> FObjectProperty*
	{
		return Holder ? FindFProperty<FObjectProperty>(Holder->GetClass(), FName(Name)) : nullptr;
	};

	//swap in the clear weather sounds
	if (bMute)
	{
		UClass* ClearClass = LoadClass<AActor>(nullptr, WinterGame::WeatherClearClass, nullptr, LOAD_NoWarn | LOAD_Quiet);
		UObject* Clear = ClearClass ? ClearClass->GetDefaultObject() : nullptr;
		FObjectProperty* ClearEvent = Find(Clear, WinterGame::WeatherSoundEventProperty);
		FObjectProperty* ClearState = Find(Clear, WinterGame::WeatherSoundStateProperty);
		if (!Clear || !ClearEvent || !ClearState)
		{
			static bool bWarned = false;
			if (!bWarned)
			{
				bWarned = true;
				UE_LOG(LogWinterFactory, Warning, TEXT("clear weather sound (%s: %s / %s) could not be found"),
					WinterGame::WeatherClearClass, WinterGame::WeatherSoundEventProperty, WinterGame::WeatherSoundStateProperty);
			}
			return;
		}
		UObject* const ClearEventObject = ClearEvent->GetObjectPropertyValue_InContainer(Clear);
		UObject* const ClearStateObject = ClearState->GetObjectPropertyValue_InContainer(Clear);

		TArray<UObject*> Holders;
		for (const TCHAR* Path : WinterGame::WeatherRainClasses)
		{
			if (UClass* RainClass = LoadClass<AActor>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
			{
				Holders.Add(RainClass->GetDefaultObject());
				ForEachObjectOfClass(RainClass, [&Holders](UObject* Object)
				{
					if (!Object->HasAnyFlags(RF_ClassDefaultObject))
					{
						Holders.AddUnique(Object);
					}
				});
			}
		}

		for (UObject* Holder : Holders)
		{
			FObjectProperty* EventProperty = Find(Holder, WinterGame::WeatherSoundEventProperty);
			FObjectProperty* StateProperty = Find(Holder, WinterGame::WeatherSoundStateProperty);
			if (!EventProperty || !StateProperty)
			{
				continue;
			}
			FMutedWeather& Saved = MutedWeathers.AddDefaulted_GetRef();
			Saved.Holder = Holder;
			Saved.Event = EventProperty->GetObjectPropertyValue_InContainer(Holder);
			Saved.State = StateProperty->GetObjectPropertyValue_InContainer(Holder);
			if (ClearEventObject == nullptr || ClearEventObject->IsA(EventProperty->PropertyClass))
			{
				EventProperty->SetObjectPropertyValue_InContainer(Holder, ClearEventObject);
			}
			if (ClearStateObject == nullptr || ClearStateObject->IsA(StateProperty->PropertyClass))
			{
				StateProperty->SetObjectPropertyValue_InContainer(Holder, ClearStateObject);
			}
		}
		bRainMuted = true;
		return;
	}

	//return to default
	for (const FMutedWeather& Saved : MutedWeathers)
	{
		UObject* Holder = Saved.Holder.Get();
		FObjectProperty* EventProperty = Find(Holder, WinterGame::WeatherSoundEventProperty);
		FObjectProperty* StateProperty = Find(Holder, WinterGame::WeatherSoundStateProperty);
		if (Holder && EventProperty && StateProperty)
		{
			EventProperty->SetObjectPropertyValue_InContainer(Holder, Saved.Event.Get());
			StateProperty->SetObjectPropertyValue_InContainer(Holder, Saved.State.Get());
		}
	}
	MutedWeathers.Reset();
	bRainMuted = false;
}

//spawn + attach effect
UNiagaraComponent* FWinterSnowfall::EnsureEffect(UWorld& Owner, TWeakObjectPtr<UNiagaraComponent>& Slot, const TCHAR* SystemPath, const TCHAR* Label, const bool bWanted, bool& bWarned)
{
	UNiagaraComponent* Component = Slot.Get();
	if (!bWanted)
	{
		if (Component && IsValid(Component))
		{
			Component->DestroyComponent();
		}
		Slot.Reset();
		return nullptr;
	}

	//effects follow player
	const APlayerController* Controller = Owner.GetFirstPlayerController();
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	USceneComponent* Root = Pawn ? Pawn->GetRootComponent() : nullptr;
	if (!Root)
	{
		return nullptr;
	}

	if (Component && (!IsValid(Component) || Component->GetWorld() != &Owner))
	{
		Component = nullptr;
		Slot.Reset();
	}

	if (!Component)
	{
		UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, SystemPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!System)
		{
			if (!bWarned)
			{
				bWarned = true;
				UE_LOG(LogWinterFactory, Warning, TEXT("The %s effect '%s' could not be loaded"), Label, SystemPath);
			}
			return nullptr;
		}

		Component = UNiagaraFunctionLibrary::SpawnSystemAttached(System, Root, NAME_None, FVector::ZeroVector, FRotator::ZeroRotator,
			EAttachLocation::KeepRelativeOffset, /*bAutoDestroy*/ false, /*bAutoActivate*/ true, ENCPoolMethod::None, /*bPreCullCheck*/ false);
		if (!Component)
		{
			return nullptr;
		}

		Slot = Component;
	}

	if (Component->GetAttachParent() != Root)
	{
		Component->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
	}
	if (!Component->IsActive())
	{
		Component->Activate();
	}
	return Component;
}

//snowfall + snowdrift
void FWinterSnowfall::UpdateEffects(UWorld& Owner)
{
	if (UNiagaraComponent* Snowfall = EnsureEffect(Owner, SnowfallComponent, SnowfallSystemPath, TEXT("Snowfall"), Current.bSnowfall, bWarnedAsset))
	{
		//scale effect to screen
		if (GEngine && GEngine->GameViewport)
		{
			FVector2D ViewportSize = FVector2D::ZeroVector;
			GEngine->GameViewport->GetViewportSize(ViewportSize);
			Snowfall->SetVariableVec2(FName(TEXT("ScreenRES")), ViewportSize);
		}

		const FVector Scale(Current.SnowSize);
		if (!Snowfall->GetRelativeScale3D().Equals(Scale, 1e-3))
		{
			Snowfall->SetRelativeScale3D(Scale);
		}

		const bool bShow = Cover > CoverHideBelow;
		if (Snowfall->IsVisible() != bShow)
		{
			Snowfall->SetVisibility(bShow);
		}
	}

	//snow drift
	if (UNiagaraComponent* Drift = EnsureEffect(Owner, DriftComponent, DriftSystemPath, TEXT("Snow drift"), Current.bSnowDrift, bWarnedDriftAsset))
	{
		Drift->SetVariableLinearColor(FName(TEXT("Linear Color")), DriftColor);
		Drift->SetVariableFloat(FName(TEXT("WindIntensity")), Current.DriftAmount * DriftScale * Cover);
		Drift->SetVariableFloat(FName(TEXT("RainAlpha")), 0.0f);
		const bool bShowDrift = Cover > CoverHideBelow;
		if (Drift->IsVisible() != bShowDrift)
		{
			Drift->SetVisibility(bShowDrift);
		}
	}
}

//where is open sky around player
void FWinterSnowfall::MeasureOpenBox(UWorld& Owner, FVector2D& OutShift, float& OutOpenShare) const
{
	OutShift = FVector2D::ZeroVector;
	OutOpenShare = 1.0f;

	const APlayerController* Controller = Owner.GetFirstPlayerController();
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (!Pawn || !Camera || IsMenuWorld(Owner))
	{
		return; // the main menu: nothing counts as cover
	}

	//vehicle != roof
	FCollisionQueryParams Params(SCENE_QUERY_STAT(WinterSnowfallCover), /*bTraceComplex=*/false, Pawn);
	TArray<AActor*> Attached;
	Pawn->GetAttachedActors(Attached);
	Params.AddIgnoredActors(Attached);
	if (const AActor* Parent = Pawn->GetAttachParentActor())
	{
		Params.AddIgnoredActor(Parent);
	}

	//vertical roof check
	const FVector Origin = Camera->GetCameraLocation();
	const auto IsOpen = [&](const float OffsetX, const float OffsetY)
	{
		const FVector Start = Origin + FVector(OffsetX, OffsetY, 0.0f);
		return !Owner.LineTraceTestByChannel(Start, Start + FVector::UpVector * CoverRayLength, ECC_Visibility, Params);
	};

	if (IsOpen(0.0f, 0.0f))
	{
		return;
	}

	//find open ground
	constexpr int32 Side = 2 * CoverGridSteps + 1;
	bool Open[Side][Side];
	for (int32 Y = 0; Y < Side; ++Y)
	{
		for (int32 X = 0; X < Side; ++X)
		{
			Open[Y][X] = IsOpen((X - CoverGridSteps) * CoverGridStepCm, (Y - CoverGridSteps) * CoverGridStepCm);
		}
	}

	//find box position
	const float Half = BoxHalfCm * Current.SnowSize;
	const int32 MaxStep = FMath::RoundToInt(BoxMaxShiftCm / CoverGridStepCm);
	float BestScore = -1.0f;
	float BestShare = 0.0f;
	FVector2D BestShift = FVector2D::ZeroVector;
	for (int32 SY = -MaxStep; SY <= MaxStep; ++SY)
	{
		for (int32 SX = -MaxStep; SX <= MaxStep; ++SX)
		{
			const FVector2D Shift(SX * CoverGridStepCm, SY * CoverGridStepCm);
			int32 Inside = 0;
			int32 OpenInside = 0;
			for (int32 Y = 0; Y < Side; ++Y)
			{
				for (int32 X = 0; X < Side; ++X)
				{
					const float PX = (X - CoverGridSteps) * CoverGridStepCm;
					const float PY = (Y - CoverGridSteps) * CoverGridStepCm;
					if (FMath::Abs(PX - Shift.X) <= Half && FMath::Abs(PY - Shift.Y) <= Half)
					{
						++Inside;
						OpenInside += Open[Y][X] ? 1 : 0;
					}
				}
			}
			if (Inside == 0)
			{
				continue;
			}
			const float Share = float(OpenInside) / float(Inside);
			//nearest box used
			const float Score = Share - 0.002f * (FMath::Abs(Shift.X) + FMath::Abs(Shift.Y)) / CoverGridStepCm;
			if (Score > BestScore)
			{
				BestScore = Score;
				BestShare = Share;
				BestShift = Shift;
			}
		}
	}
	OutShift = BestShift;
	OutOpenShare = BestShare;
}
