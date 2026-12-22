#include "WinterWorldSubsystem.h"
#include "FGRainOcclusionActor.h"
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

	if (URainOcclusionWorldSubsystem* Occlusion = GetWorld() ? GetWorld()->GetSubsystem<URainOcclusionWorldSubsystem>() : nullptr)
	{
		Occlusion->OnRainOcclusionSceneModified.RemoveDynamic(this, &UWinterWorldSubsystem::OnRainShapesChanged);
	}

	//stop every feature
	SnowDecal.Shutdown();
	SnowDecal.SetActorCache(nullptr);
	GroundMap.Stop();
	GroundMap.SetActorCache(nullptr);
	Imprints.Stop();
	Imprints.SetActorCache(nullptr);
	ActorCache.Stop();
	PatternMask.Stop();
	RainMap.Stop();
	WallMap.Stop();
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

	//weather look to the features
	Weather.OnLookChanged = [this](const FWinterWeatherLook& Look)
	{
		SnowDecal.SetPresence(Look.Presence);
		Overlay.SetPresence(Look.Presence);
		Fog.SetPresence(Look.Presence);
		Snowfall.SetPresence(Look.Presence);
		Snowfall.SetFalling(Look.Falling);
		Fog.SetWeatherScale(Look.FogScale);
		Fog.SetDensityScale(Look.DensityScale);
		Snowfall.SetSnowStrength(Look.SnowStrength);
		Snowfall.SetWeatherLook(Look.WindScale, Look.DriftScale);
	};

	//first apply
	ActorCache.Start(InWorld);
	SnowDecal.SetActorCache(&ActorCache);
	GroundMap.SetActorCache(&ActorCache);
	Imprints.SetActorCache(&ActorCache);
	CheckTicks = 0;
	bAssumptionsChecked = false;
	ApplySettings(FWinterSettings::Read(&InWorld));
	//before the player looks around
	RainMap.AfterLoad();
	WallMap.AfterLoad();

	//building shapes changed
	if (URainOcclusionWorldSubsystem* Occlusion = InWorld.GetSubsystem<URainOcclusionWorldSubsystem>())
	{
		Occlusion->OnRainOcclusionSceneModified.AddUniqueDynamic(this, &UWinterWorldSubsystem::OnRainShapesChanged);
	}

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

void UWinterWorldSubsystem::OnRainShapesChanged()
{
	RainMap.MarkShapesChanged();
}

//periodic check
bool UWinterWorldSubsystem::CheckSettings(float /*one frame only*/)
{
	//settings every second time
	bReadSettings = !bReadSettings;
	if (bReadSettings)
	{
		const FWinterSettings Current = FWinterSettings::Read(GetWorld());
		if (Current != AppliedSettings)
		{
			ApplySettings(Current);
		}
	}

	//refresh marks
	StencilMarker.Refresh();

	//cover maps
	if (RainMap.IsRunning())
	{
		RainMap.Update(AppliedSettings.SkyHistoryRange * 100.0f);
		SnowDecal.SetCoverTextures(RainMap);
		Snowfall.SetCoverTextures(RainMap.GetRoofMap(), RainMap.GetTerrainMap());
	}

	//cover beside walls
	if (WallMap.IsRunning())
	{
		WallMap.Update(AppliedSettings.SkyHistoryRange * 100.0f, WinterEdgeStretch(AppliedSettings.SkyPatch));
	}

	//keep decal textures up to date
	if (SnowDecal.IsRunning())
	{
		SnowDecal.SetWallTextures(WallMap.GetMap(), WallMap.GetIndex());
		SnowDecal.SetGroundTextures(Imprints.GetTexture(0), Imprints.GetTexture(1), Imprints.GetFarTexture(), GroundMap.GetHeatTexture(), PatternMask.GetFarTexture(), PatternMask.GetNearTexture());
	}

	if (GetWorld())
	{
		SnowDecal.KeepPaused(*GetWorld());
	}

	//weather
	Weather.Refresh();
	//winter has faded out, or is coming back
	if (Weather.IsWinterAway() != bWinterAway)
	{
		ApplySettings(AppliedSettings);
	}
	Snowfall.SetWeather(Weather.GetWeatherName());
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
	UWorld* World = GetWorld();

	//these two also run while away
	if (World && NewSettings.bEnabled)
	{
		Weather.Start(*World, NewSettings);
		Snowfall.Start(*World, NewSettings);
	}
	else
	{
		Snowfall.Stop();
		Weather.Stop();
	}

	//weather not listed: nothing runs
	const bool bAway = Weather.IsWinterAway();
	bWinterAway = bAway;
	const bool bWinter = World && NewSettings.bEnabled && !bAway;

	//stencil ready before the decal
	const FString NeededCVars = bWinter ? TEXT("r.CustomDepth.Order=0;") : TEXT("");
	ApplyCVars(NeededCVars);

	//features
	if (bWinter)
	{
		ActorCache.Start(*World);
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

		//fog
		Fog.Start(*World, NewSettings);

		//cover maps
		if (NewSettings.bSkyHide || (NewSettings.bSnowfall && NewSettings.bSnowfallCover))
		{
			RainMap.Start(*World);
		}
		else
		{
			RainMap.Stop();
		}

		//walls map, not for rain only
		if (NewSettings.bSkyHide && NewSettings.SkyHigh < WinterRainOnlyAngle)
		{
			WallMap.Start(*World);
		}
		else
		{
			WallMap.Stop();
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
		SnowDecal.SetCoverTextures(RainMap);
		//its material comes from the decal
		StencilMarker.SetGlass(SnowDecal.GetGlassMaterial());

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
		//away keeps the marks for next time, switched off removes all
		const bool bKeep = World && NewSettings.bEnabled;
		Overlay.Stop();
		if (bKeep)
		{
			StencilMarker.Pause(NewSettings);
			SnowDecal.Pause();
		}
		else
		{
			StencilMarker.Stop();
			SnowDecal.Stop();
		}
		Fog.Stop();
		RainMap.Stop();
		WallMap.Stop();
		PatternMask.Stop();
		GroundMap.Stop();
		Imprints.Stop();
		ActorCache.Stop();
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
