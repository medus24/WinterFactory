#include "WinterCore.h"
#include "FGCharacterPlayer.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "NiagaraSystem.h"
#include "UObject/UObjectGlobals.h"
#include "WinterSettings.h"
#include "WinterBuildings.h"

DEFINE_LOG_CATEGORY(LogWinterFactory);

void FWinterFactoryModule::StartupModule()
{
	//Hook for outline fix
	WinterOutlineHooks::Install();
}

void FWinterFactoryModule::ShutdownModule()
{
	//Hook for outline fix
	WinterOutlineHooks::Remove();
}

IMPLEMENT_MODULE(FWinterFactoryModule, WinterFactory)

//check logs
namespace
{
	struct FReport
	{
		FString Text;
		int32 Failures = 0;
		int32 Warnings = 0;

		void Fail(const FString& Name, const FString& Why)
		{
			++Failures;
			Text += FString::Printf(TEXT("\n  FAIL %s: %s"), *Name, *Why);
		}

		void Warn(const FString& Name, const FString& Why)
		{
			++Warnings;
			Text += FString::Printf(TEXT("\n  WARN %s: %s"), *Name, *Why);
		}
	};

	UObject* LoadQuiet(const TCHAR* Path)
	{
		return StaticLoadObject(UObject::StaticClass(), nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	}

	FString ShortName(const TCHAR* Path)
	{
		const FString Full(Path);
		int32 Slash = INDEX_NONE;
		return Full.FindLastChar(TEXT('/'), Slash) ? Full.Mid(Slash + 1) : Full;
	}

	template <typename T>
	T* Need(FReport& Report, const TCHAR* Path)
	{
		T* Object = Cast<T>(LoadQuiet(Path));
		if (!Object)
		{
			Report.Fail(ShortName(Path), TEXT("not found or unexpected"));
		}
		return Object;
	}
}

//start check
FString WinterAssumptions::Check(int32& OutFailures, int32& OutWarnings)
{
	FReport Report;

	//weather
	if (UMaterialParameterCollection* Weather = Need<UMaterialParameterCollection>(Report, WinterGame::WeatherCollection))
	{
		for (const TCHAR* Name : WinterGame::WeatherScalars)
		{
			if (!Weather->GetScalarParameterByName(FName(Name)))
			{
				Report.Fail(FString::Printf(TEXT("MPC_Weather.%s"), Name), TEXT("incorrect parameter"));
			}
		}
	}

	//effects + textures
	for (const TCHAR* Path : { WinterGame::SnowfallSystem, WinterGame::DriftSystem })
	{
		Need<UNiagaraSystem>(Report, Path);
	}
	for (const TCHAR* Path : { WinterGame::SnowNormalTexture, WinterGame::SnowMaskTexture })
	{
		Need<UTexture>(Report, Path);
	}

	//patterns
	if (UMaterialInterface* Pattern = Need<UMaterialInterface>(Report, WinterGame::PatternMaterial))
	{
		TArray<FMaterialParameterInfo> Scalars;
		TArray<FMaterialParameterInfo> Vectors;
		TArray<FGuid> Ids;
		Pattern->GetAllScalarParameterInfo(Scalars, Ids);
		Ids.Reset();
		Pattern->GetAllVectorParameterInfo(Vectors, Ids);
		const auto Has = [](const TArray<FMaterialParameterInfo>& List, const TCHAR* Name)
		{
			return List.ContainsByPredicate([Name](const FMaterialParameterInfo& Info) { return Info.Name == FName(Name); });
		};
		if (!Has(Vectors, WinterGame::PatternColorParameter))
		{
			Report.Warn(FString::Printf(TEXT("MM_BakedStencil_01.%s"), WinterGame::PatternColorParameter), TEXT("pattern material incorrect"));
		}
		if (!Has(Scalars, WinterGame::PatternOpacityParameter))
		{
			Report.Warn(FString::Printf(TEXT("MM_BakedStencil_01.%s"), WinterGame::PatternOpacityParameter), TEXT("pattern material incorrect"));
		}
	}

	//player sliding
	if (!AFGCharacterPlayer::StaticClass()->FindFunctionByName(FName(WinterGame::PlayerSlidingFunction)))
	{
		Report.Warn(FString::Printf(TEXT("FGCharacterPlayer.%s"), WinterGame::PlayerSlidingFunction), TEXT("sliding function not found"));
	}

	//mute rain
	{
		const UClass* RainAudio = FindObject<UClass>(nullptr, WinterGame::RainAudioClass);
		for (const TCHAR* Name : { WinterGame::RainAudioActiveFunction, WinterGame::RainAudioEnableFunction, WinterGame::RainAudioDisableFunction })
		{
			if (!RainAudio || !RainAudio->FindFunctionByName(FName(Name)))
			{
				Report.Warn(FString::Printf(TEXT("FGRainAudioSubsystem.%s"), Name), TEXT("mute rain function not found"));
			}
		}
	}

	//console
	for (const TCHAR* Name : WinterGame::ConsoleVariables)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (!Variable)
		{
			Report.Fail(Name, TEXT("console variable not found"));
		}
	}
	if (const IConsoleVariable* DBuffer = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DBuffer")))
	{
		if (DBuffer->GetInt() != 0)
		{
			Report.Warn(TEXT("r.DBuffer"), TEXT("DBuffer present"));
		}
	}

	//custom assets
	for (const TCHAR* Path : { WinterGame::ModCollection, WinterGame::ModFogMaterial, WinterGame::ModAccumulateMaterial, WinterGame::ModPatternDiffMaterial, WinterGame::ModImprintStampMaterial, WinterGame::ModImprintFarMaterial, WinterGame::ModImprintCopyMaterial })
	{
		Need<UObject>(Report, Path);
	}
	for (const TCHAR* Name : WinterGame::ModDecalInstances)
	{
		const FString Path = FString::Printf(TEXT("/WinterFactory/Materials/%s.%s"), Name, Name);
		Need<UMaterialInterface>(Report, *Path);
	}

	OutFailures = Report.Failures;
	OutWarnings = Report.Warnings;
	return Report.Text;
}
