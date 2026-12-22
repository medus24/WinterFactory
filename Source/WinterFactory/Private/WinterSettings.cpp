#include "WinterSettings.h"
#include "Configuration/ConfigManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"
#include "Engine/Engine.h"
#include "WinterCore.h"
#include "WinterFactory_ConfigurationStruct.h"

namespace
{
	//settings page
	const FConfigId WinterConfigId{WinterConfigModReference, TEXT("")};

	//limit struct
	struct FLimit
	{
		const TCHAR* Key;
		float Min;
		float Max;
	};

	//slider ranges
	const FLimit Limits[] =
	{
		{ TEXT("SnowTexture"), 0.0f, 2.0f },
		{ TEXT("FootprintSeconds"), 10.0f, 300.0f },
		{ TEXT("SnowAmount"), 0.0f, 20.0f },
		{ TEXT("SnowfallRange"), 5.0f, 35.0f },
		{ TEXT("SnowfallWind"), 0.0f, 4.0f },
		{ TEXT("DriftAmount"), 0.0f, 10.0f },
		{ TEXT("WindBoost"), 0.0f, 5.0f },
		{ TEXT("AuroraBoost"), 1.0f, 10.0f },
		{ TEXT("FogBrightness"), 0.0f, 4.0f },
		{ TEXT("FogNear"), 0.05f, 1.0f },
		{ TEXT("SkyHistoryRange"), 20.0f, 1000.0f },
		{ TEXT("SkyPatch"), 0.0f, 1000.0f },
		{ TEXT("SkyHigh"), 0.01f, 1.0f },
		{ TEXT("SkyGrain"), 0.5f, 100.0f },
	};

	const FLimit* FindLimit(const FString& Key)
	{
		for (const FLimit& Limit : Limits)
		{
			if (Key.Equals(Limit.Key, ESearchCase::IgnoreCase))
			{
				return &Limit;
			}
		}
		return nullptr;
	}

	//remove key
	FString KeyOf(const FProperty* Property)
	{
		FString Name = Property->GetName();
		if (CastField<FBoolProperty>(Property) && Name.Len() > 1 && Name[0] == TEXT('b') && FChar::IsUpper(Name[1]))
		{
			Name = Name.RightChop(1);
		}
		return Name;
	}

	//setting by name
	const FProperty* FindSetting(const FString& Key)
	{
		for (TFieldIterator<FProperty> It(FWinterSettings::StaticStruct()); It; ++It)
		{
			if (KeyOf(*It).Equals(Key, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	//read + write any setting type
	bool GetNumber(const FProperty* Property, const void* Container, double& OutNumber)
	{
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
		{
			OutNumber = Bool->GetPropertyValue_InContainer(Container) ? 1.0 : 0.0;
			return true;
		}
		if (const FFloatProperty* Float = CastField<FFloatProperty>(Property))
		{
			OutNumber = Float->GetPropertyValue_InContainer(Container);
			return true;
		}
		if (const FIntProperty* Int = CastField<FIntProperty>(Property))
		{
			OutNumber = Int->GetPropertyValue_InContainer(Container);
			return true;
		}
		return false;
	}

	void SetNumber(const FProperty* Property, void* Container, const double Number)
	{
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
		{
			Bool->SetPropertyValue_InContainer(Container, Number > 0.5);
		}
		else if (const FFloatProperty* Float = CastField<FFloatProperty>(Property))
		{
			Float->SetPropertyValue_InContainer(Container, static_cast<float>(Number));
		}
		else if (const FIntProperty* Int = CastField<FIntProperty>(Property))
		{
			Int->SetPropertyValue_InContainer(Container, FMath::RoundToInt(static_cast<float>(Number)));
		}
	}


	//page value, setting, range
	struct FField
	{
		const FProperty* Page;
		const FProperty* Setting;
		const FLimit* Limit;
	};

	//matched once
	const TArray<FField>& Fields()
	{
		static const TArray<FField> Table = []
		{
			TArray<FField> Found;
			for (TFieldIterator<FProperty> It(FWinterFactory_ConfigurationStruct::StaticStruct()); It; ++It)
			{
				if (const FProperty* Setting = FindSetting(It->GetName()))
				{
					Found.Add({ *It, Setting, FindLimit(KeyOf(Setting)) });
				}
			}
			return Found;
		}();
		return Table;
	}

	//settings page -> settings
	void ApplyConfigPage(const UWorld* World, FWinterSettings& Settings)
	{
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		UConfigManager* ConfigManager = GameInstance ? GameInstance->GetSubsystem<UConfigManager>() : nullptr;
		if (!ConfigManager)
		{
			return;
		}

		//defaults first, page overwrites
		FWinterFactory_ConfigurationStruct Config;
		for (const FField& Field : Fields())
		{
			double Number = 0.0;
			if (GetNumber(Field.Setting, &Settings, Number))
			{
				SetNumber(Field.Page, &Config, Number);
			}
		}

		ConfigManager->FillConfigurationStruct(WinterConfigId, FDynamicStructInfo{FWinterFactory_ConfigurationStruct::StaticStruct(), &Config});

		//copy back, clamped
		for (const FField& Field : Fields())
		{
			double Number = 0.0;
			if (GetNumber(Field.Page, &Config, Number))
			{
				const float Value = static_cast<float>(Number);
				SetNumber(Field.Setting, &Settings, Field.Limit ? FMath::Clamp(Value, Field.Limit->Min, Field.Limit->Max) : Value);
			}
		}
	}
}

//current settings
FWinterSettings FWinterSettings::Read(const UWorld* World)
{
	FWinterSettings Settings;
	ApplyConfigPage(World, Settings);
	return Settings;
}
