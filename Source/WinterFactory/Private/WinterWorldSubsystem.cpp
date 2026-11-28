#include "WinterWorldSubsystem.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "WinterCore.h"
#include "WinterSettings.h"

//subsystem of this world
UWinterWorldSubsystem* UWinterWorldSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return UWorld::GetSubsystem<UWinterWorldSubsystem>(World);
}

bool UWinterWorldSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	//not on dedicated server
	return Super::ShouldCreateSubsystem(Outer) && !IsRunningDedicatedServer();
}

bool UWinterWorldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	//game worlds only
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

//world end
void UWinterWorldSubsystem::Deinitialize()
{
	if (SettingsTickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(SettingsTickerHandle);
		SettingsTickerHandle.Reset();
	}

	RestoreCVars();

	//stop every feature
	SnowDecal.Shutdown();
	GroundMap.Stop();
	Imprints.Stop();
	PatternMask.Stop();
	SkyHistory.Stop();
	Overlay.Stop();
	StencilMarker.Shutdown();
	Fog.Shutdown();
	Snowfall.Shutdown();
	Weather.Stop();

	Super::Deinitialize();
}

//world start
void UWinterWorldSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	//first apply
	CheckTicks = 0;
	bAssumptionsChecked = false;
	ApplySettings(FWinterSettings::Read(&InWorld));

	//settings check 4x per second
	if (!SettingsTickerHandle.IsValid())
	{
		SettingsTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &UWinterWorldSubsystem::CheckSettings), 0.25f);
	}
}

bool UWinterWorldSubsystem::IsTickable() const
{
	//features tick on their own
	return false;
}

TStatId UWinterWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UWinterWorldSubsystem, STATGROUP_Tickables);
}

//periodic check
bool UWinterWorldSubsystem::CheckSettings(const float DeltaTime)
{
	const FWinterSettings Current = FWinterSettings::Read(GetWorld());
	if (Current != AppliedSettings)
	{
		ApplySettings(Current);
	}

	//refresh marks
	StencilMarker.Refresh();

	//keep decal textures up to date
	if (SnowDecal.IsRunning())
	{
		SnowDecal.SetGroundTextures(Imprints.GetTexture(0), Imprints.GetTexture(1), Imprints.GetFarTexture(), GroundMap.GetHeatTexture(), PatternMask.GetFarTexture(), PatternMask.GetNearTexture());
	}

	//weather
	Weather.Refresh(DeltaTime);
	const FWinterWeatherLook& Look = Weather.GetLook();
	Fog.SetWeatherScale(Look.FogScale);
	Fog.SetDensityScale(Look.DensityScale);
	Snowfall.SetSnowStrength(Look.SnowStrength);
	Snowfall.SetWeatherLook(Look.WindScale, Look.DriftScale);
	Snowfall.Refresh();

	//game check once after ~7s
	if (!bAssumptionsChecked && ++CheckTicks >= 28)
	{
		bAssumptionsChecked = true;
		CheckGameAssumptions();
	}

	return true;
}

//apply settings
void UWinterWorldSubsystem::ApplySettings(const FWinterSettings& NewSettings)
{
	AppliedSettings = NewSettings;
	//console variables
	//CustomDepth.Order=0 - stencil ready before the decal
	//distance field - cover hiding up to 400 m
	FString NeededCVars;
	if (NewSettings.bEnabled)
	{
		NeededCVars = TEXT("r.CustomDepth.Order=0;");
		if (NewSettings.bSkyHide)
		{
			NeededCVars += TEXT("r.AOGlobalDistanceField.FastCameraMode=0;r.AOGlobalDistanceField.NumClipmaps=5;");
		}
	}
	ApplyCVars(NeededCVars);

	//features
	UWorld* World = GetWorld();
	if (World && NewSettings.bEnabled)
	{
		if (!Overlay.IsRunning())
		{
			Overlay.Start(*World, NewSettings);
		}

		if (StencilMarker.IsRunning())
		{
			StencilMarker.Apply(NewSettings);
		}
		else
		{
			StencilMarker.Start(*World, NewSettings);
		}

		//weather, fog, snowfall
		Weather.Start(*World, NewSettings);
		Fog.Start(*World, NewSettings);
		Snowfall.Start(*World, NewSettings);

		//snow cover hiding
		if (NewSettings.bSkyHide)
		{
			if (SkyHistory.IsRunning())
			{
				SkyHistory.Apply(NewSettings);
			}
			else
			{
				SkyHistory.Start(*World, NewSettings);
			}
		}
		else
		{
			SkyHistory.Stop();
		}

		//clear patterns
		if (NewSettings.bPatternsClear)
		{
			PatternMask.Start(*World, NewSettings, &StencilMarker);
		}
		else
		{
			PatternMask.Stop();
		}

		//snow decal
		if (SnowDecal.IsRunning())
		{
			SnowDecal.Apply(NewSettings);
		}
		else
		{
			SnowDecal.Start(*World, NewSettings);
		}
		SnowDecal.SetSkyHistoryTexture(NewSettings.bSkyHide ? SkyHistory.GetHistoryTexture() : nullptr);

		//footprints
		if (NewSettings.bFootprints)
		{
			Imprints.Start(*World, NewSettings);
		}
		else
		{
			Imprints.Stop();
		}

		//warm machines (stops itself when off)
		GroundMap.Start(*World, NewSettings);
		SnowDecal.SetGroundTextures(Imprints.GetTexture(0), Imprints.GetTexture(1), Imprints.GetFarTexture(), GroundMap.GetHeatTexture(), PatternMask.GetFarTexture(), PatternMask.GetNearTexture());
	}
	else
	{
		//disabled - everything gone
		Overlay.Stop();
		StencilMarker.Stop();
		Fog.Stop();
		Snowfall.Stop();
		Weather.Stop();
		SkyHistory.Stop();
		SnowDecal.Stop();
		PatternMask.Stop();
		GroundMap.Stop();
		Imprints.Stop();
	}
}

//console variables
void UWinterWorldSubsystem::ApplyCVars(const FString& Text)
{
	if (Text == AppliedCVars)
	{
		return;
	}

	//wanted values
	TMap<FString, FString> Wanted;
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT(";"), true);
	for (const FString& Part : Parts)
	{
		FString Name;
		FString Value;
		if (Part.Split(TEXT("="), &Name, &Value))
		{
			Name.TrimStartAndEndInline();
			Value.TrimStartAndEndInline();
			if (!Name.IsEmpty())
			{
				Wanted.Add(Name, Value);
			}
		}
	}

	//return unused ones
	for (auto It = OriginalCVars.CreateIterator(); It; ++It)
	{
		if (!Wanted.Contains(It.Key()))
		{
			if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*It.Key()))
			{
				Variable->Set(*It.Value(), ECVF_SetByCode);
			}
			It.RemoveCurrent();
		}
	}

	//set, remember old value
	for (const TPair<FString, FString>& Entry : Wanted)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Entry.Key);
		if (!Variable)
		{
			UE_LOG(LogWinterFactory, Warning, TEXT("There is no console variable '%s'"), *Entry.Key);
			continue;
		}
		if (!OriginalCVars.Contains(Entry.Key))
		{
			OriginalCVars.Add(Entry.Key, Variable->GetString());
		}
		Variable->Set(*Entry.Value, ECVF_SetByCode);
	}

	AppliedCVars = Text;
}

//return to default
void UWinterWorldSubsystem::RestoreCVars()
{
	for (const TPair<FString, FString>& Entry : OriginalCVars)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Entry.Key))
		{
			Variable->Set(*Entry.Value, ECVF_SetByCode);
		}
	}
	OriginalCVars.Reset();
	AppliedCVars.Reset();
}

//game update check
void UWinterWorldSubsystem::CheckGameAssumptions()
{
	if (!AppliedSettings.bEnabled)
	{
		return;
	}

	//log what changed
	int32 Failures = 0;
	int32 Warnings = 0;
	const FString Problems = WinterAssumptions::Check(Failures, Warnings);
	if (Failures > 0 || Warnings > 0)
	{
		UE_LOG(LogWinterFactory, Warning, TEXT("A game update changed something the mod uses (%d failed, %d warnings); the features that use it may not work:%s"), Failures, Warnings, *Problems);
	}
}
