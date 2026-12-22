#include "WinterConfigPage.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Configuration/ConfigManager.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Configuration/Properties/ConfigPropertyInteger.h"
#include "Configuration/Properties/ConfigPropertySection.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "WinterCore.h"
#include "WinterSettings.h"

//settings widget
namespace
{
	//enable
	const TCHAR* const EnabledKey = TEXT("Enabled");

	//switch for the whole list
	const TCHAR* const AllWeathersKey = TEXT("SnowWeathers");

	constexpr float UpdateInterval = 0.1f;
	constexpr float FindInterval = 0.5f;
	constexpr int32 MaxSearches = 8;

	//dim level
	constexpr float DimOpacity = 0.4f;

	//indent level
	constexpr float IndentPixels = 26.0f;
	constexpr double ResetConfirmSeconds = 4.0;

	//page order
	enum class EKind : uint8 { Row, Header };

	struct FItem
	{
		EKind Kind;
		const TCHAR* Key;
		int32 List = -1;          //the list the row is in
		int32 Opens = -1;         //list under the row
	};

	constexpr FItem RowItem(const TCHAR* Setting) { return { EKind::Row, Setting }; }
	constexpr FItem HeaderItem(const TCHAR* Title) { return { EKind::Header, Title }; }
	constexpr FItem OpenerItem(const TCHAR* Setting, int32 List) { return { EKind::Row, Setting, -1, List }; }
	constexpr FItem FoldedItem(const TCHAR* Setting, int32 List) { return { EKind::Row, Setting, List }; }
	//closed, open arrow
	const TCHAR* const ClosedMark = TEXT("  [+]");
	const TCHAR* const OpenMark = TEXT("  [-]");

	//windget layout
	const FItem Layout[] = {
		RowItem(TEXT("Enabled")),

		HeaderItem(TEXT("Snow")),
		RowItem(TEXT("Footprints")),
		RowItem(TEXT("FootprintSeconds")),
		RowItem(TEXT("FoundationSnow")),
		RowItem(TEXT("StructureSnow")),
		RowItem(TEXT("IcedVehicles")),
		RowItem(TEXT("FrozenItems")),
		RowItem(TEXT("TreeSnow")),
		RowItem(TEXT("SignSnow")),
		RowItem(TEXT("SnowCreatures")),
		RowItem(TEXT("SnowPlayers")),
		RowItem(TEXT("ProductionSnow")),
		RowItem(TEXT("RailSnow")),
		RowItem(TEXT("OtherSnow")),
		RowItem(TEXT("GlassSnow")),
		RowItem(TEXT("SnowTexture")),
		RowItem(TEXT("RealSnowTexture")),
		OpenerItem(TEXT("FlatSnow"), 0),
		FoldedItem(TEXT("FlatTerrain"), 0),
		FoldedItem(TEXT("FlatCliffs"), 0),
		FoldedItem(TEXT("FlatRocks"), 0),
		FoldedItem(TEXT("FlatTrees"), 0),
		FoldedItem(TEXT("FlatBushes"), 0),
		FoldedItem(TEXT("FlatGrass"), 0),
		FoldedItem(TEXT("FlatPlants"), 0),
		FoldedItem(TEXT("FlatResourceNodes"), 0),
		FoldedItem(TEXT("FlatOther"), 0),
		RowItem(TEXT("SkyHide")),           //snow cover
		RowItem(TEXT("SkyHistoryRange")),
		RowItem(TEXT("SkyHigh")),
		RowItem(TEXT("SkyPatch")),
		RowItem(TEXT("SkyGrain")),
		RowItem(TEXT("WarmMachines")),
		RowItem(TEXT("PatternsClear")),

		HeaderItem(TEXT("Snowfall")),
		RowItem(TEXT("Snowfall")),
		RowItem(TEXT("SnowAmount")),
		RowItem(TEXT("SnowfallRange")),
		RowItem(TEXT("SnowfallWind")),
		RowItem(TEXT("SnowfallWhite")),
		RowItem(TEXT("SnowDrift")),
		RowItem(TEXT("DriftAmount")),
		RowItem(TEXT("SnowfallCover")),
		RowItem(TEXT("SnowfallShift")),
		RowItem(TEXT("MuteRain")),

		HeaderItem(TEXT("Weather")),
		OpenerItem(TEXT("SnowWeathers"), 1),
		FoldedItem(TEXT("SnowInClear"), 1),
		FoldedItem(TEXT("SnowInDefault"), 1),
		FoldedItem(TEXT("SnowInOvercast"), 1),
		FoldedItem(TEXT("SnowInWindy"), 1),
		FoldedItem(TEXT("SnowInLightRain"), 1),
		FoldedItem(TEXT("SnowInMediumRain"), 1),
		FoldedItem(TEXT("SnowInHeavyRain"), 1),
		FoldedItem(TEXT("SnowInThunderstorm"), 1),
		FoldedItem(TEXT("SnowInRainbow"), 1),
		FoldedItem(TEXT("SnowInAurora"), 1),
		RowItem(TEXT("WeatherVariety")),
		RowItem(TEXT("StrongerWind")),
		RowItem(TEXT("WindBoost")),
		RowItem(TEXT("AuroraBoost")),

		HeaderItem(TEXT("Fog")),
		RowItem(TEXT("AltitudeFog")),
		RowItem(TEXT("FogNear")),
		RowItem(TEXT("FogCorrection")),
		RowItem(TEXT("FogBrightness")),
	};

	//setting dependancy
	struct FDependency
	{
		const TCHAR* Setting;
		const TCHAR* DependsOn;
	};

	const FDependency Dependencies[] = {
		{ TEXT("SnowAmount"),       TEXT("Snowfall") },
		{ TEXT("SnowfallRange"),    TEXT("Snowfall") },
		{ TEXT("SnowfallWind"),     TEXT("Snowfall") },
		{ TEXT("SnowfallWhite"),    TEXT("Snowfall") },
		{ TEXT("SnowDrift"),        TEXT("Snowfall") },
		{ TEXT("DriftAmount"),      TEXT("Snowfall") },
		{ TEXT("DriftAmount"),      TEXT("SnowDrift") },
		{ TEXT("SnowfallCover"),    TEXT("Snowfall") },
		{ TEXT("SnowfallShift"),    TEXT("Snowfall") },
		{ TEXT("SnowfallShift"),    TEXT("SnowfallCover") },
		{ TEXT("MuteRain"),         TEXT("Snowfall") },
		{ TEXT("WindBoost"),        TEXT("StrongerWind") },
		{ TEXT("FogBrightness"),    TEXT("FogCorrection") },
		{ TEXT("FogNear"),          TEXT("AltitudeFog") },
		{ TEXT("SkyHistoryRange"),  TEXT("SkyHide") },
		{ TEXT("SkyPatch"),         TEXT("SkyHide") },
		{ TEXT("SkyGrain"),         TEXT("SkyHide") },
		{ TEXT("SkyHigh"),          TEXT("SkyHide") },
		{ TEXT("FootprintSeconds"), TEXT("Footprints") },
		{ TEXT("FlatTerrain"),       TEXT("FlatSnow") },
		{ TEXT("FlatCliffs"),        TEXT("FlatSnow") },
		{ TEXT("FlatRocks"),         TEXT("FlatSnow") },
		{ TEXT("FlatTrees"),         TEXT("FlatSnow") },
		{ TEXT("FlatBushes"),        TEXT("FlatSnow") },
		{ TEXT("FlatGrass"),         TEXT("FlatSnow") },
		{ TEXT("FlatPlants"),        TEXT("FlatSnow") },
		{ TEXT("FlatResourceNodes"), TEXT("FlatSnow") },
		{ TEXT("FlatOther"),         TEXT("FlatSnow") },
	};

	using FProperties = TMap<FString, TObjectPtr<UConfigProperty>>;

	//settings of the mod
	const FProperties* FindProperties(const UObject* Context)
	{
		const UWorld* World = Context ? Context->GetWorld() : nullptr;
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		UConfigManager* ConfigManager = GameInstance ? GameInstance->GetSubsystem<UConfigManager>() : nullptr;
		const UConfigPropertySection* Root = ConfigManager ? ConfigManager->GetConfigurationRootSection(FConfigId{WinterConfigModReference, TEXT("")}) : nullptr;
		return Root ? &Root->SectionProperties : nullptr;
	}

	//counts as ON
	bool IsOn(const FProperties& Properties, const FString& Key)
	{
		const TObjectPtr<UConfigProperty>* Found = Properties.Find(Key);
		const UConfigProperty* Property = Found ? Found->Get() : nullptr;
		if (const UConfigPropertyBool* Switch = Cast<UConfigPropertyBool>(Property))
		{
			return Switch->Value;
		}
		if (const UConfigPropertyInteger* Number = Cast<UConfigPropertyInteger>(Property))
		{
			return Number->Value != 0;
		}
		return true;
	}

	//parent setting is off
	bool IsDimmed(const FProperties& Properties, const FString& Key)
	{
		for (const FDependency& Dependency : Dependencies)
		{
			if (Key == Dependency.Setting && !IsOn(Properties, Dependency.DependsOn))
			{
				return true;
			}
		}
		return false;
	}

	//dependance offset
	int32 IndentOf(const FString& Key)
	{
		int32 Depth = 0;
		FString Current = Key;
		for (int32 Guard = 0; Guard < 4; ++Guard)
		{
			const FDependency* Nearest = nullptr;
			for (const FDependency& Dependency : Dependencies)
			{
				if (Current == Dependency.Setting)
				{
					Nearest = &Dependency;
				}
			}
			if (!Nearest)
			{
				break;
			}
			++Depth;
			Current = Nearest->DependsOn;
		}
		return Depth;
	}

	//invisible button over the row
	UButton* MakeRowButton(UObject* Outer, UWidget* Row)
	{
		UButton* Button = NewObject<UButton>(Outer);
		FSlateBrush Nothing;
		Nothing.DrawAs = ESlateBrushDrawType::NoDrawType;
		FButtonStyle Style = Button->GetStyle();
		Style.SetNormal(Nothing).SetHovered(Nothing).SetPressed(Nothing).SetNormalPadding(FMargin(0.0f)).SetPressedPadding(FMargin(0.0f));
		Button->SetStyle(Style);
		Button->SetCursor(EMouseCursor::Hand);
		if (UButtonSlot* Content = Cast<UButtonSlot>(Button->AddChild(Row)))
		{
			Content->SetPadding(FMargin(0.0f));
			Content->SetHorizontalAlignment(HAlign_Fill);
			Content->SetVerticalAlignment(VAlign_Fill);
		}
		return Button;
	}

	//accent colour
	FLinearColor AccentColor() { return FLinearColor::FromSRGBColor(FColor(116, 200, 254)); }

	//orange -> accent
	bool Recolour(FLinearColor& Colour)
	{
		const FLinearColor Hsv = Colour.LinearRGBToHSV();     //hue in degrees, saturation, value
		if (Hsv.R < 5.0f || Hsv.R > 40.0f || Hsv.G < 0.6f || Hsv.B < 0.1f)
		{
			return false;
		}
		const FLinearColor Accent = AccentColor();
		Colour = FLinearColor(Accent.R * Hsv.B, Accent.G * Hsv.B, Accent.B * Hsv.B, Colour.A);
		return true;
	}

	//also inside row widgets
	void RecolourTree(UWidget* Widget)
	{
		if (!Widget)
		{
			return;
		}
		if (const UUserWidget* Own = Cast<UUserWidget>(Widget))
		{
			RecolourTree(Own->WidgetTree ? Own->WidgetTree->RootWidget : nullptr);
			return;
		}
		if (UImage* Image = Cast<UImage>(Widget))
		{
			FSlateBrush Brush = Image->GetBrush();
			FLinearColor Tint = Brush.TintColor.GetSpecifiedColor();
			if (Brush.TintColor.IsColorSpecified() && Recolour(Tint))
			{
				Brush.TintColor = FSlateColor(Tint);
				Image->SetBrush(Brush);
			}
			FLinearColor Colour = Image->GetColorAndOpacity();
			if (Recolour(Colour))
			{
				Image->SetColorAndOpacity(Colour);
			}
		}
		else if (UTextBlock* Text = Cast<UTextBlock>(Widget))
		{
			const FSlateColor Now = Text->GetColorAndOpacity();
			FLinearColor Colour = Now.GetSpecifiedColor();
			if (Now.IsColorSpecified() && Recolour(Colour))
			{
				Text->SetColorAndOpacity(FSlateColor(Colour));
			}
		}
		else if (UBorder* Border = Cast<UBorder>(Widget))
		{
			FLinearColor Colour = Border->GetBrushColor();
			if (Recolour(Colour))
			{
				Border->SetBrushColor(Colour);
			}
		}
		else if (UButton* Button = Cast<UButton>(Widget))
		{
			FLinearColor Colour = Button->GetBackgroundColor();
			if (Recolour(Colour))
			{
				Button->SetBackgroundColor(Colour);
			}
		}
		if (const UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
		{
			for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
			{
				RecolourTree(Panel->GetChildAt(Index));
			}
		}
	}

	//header
	UWidget* MakeHeader(UObject* Outer, const FString& TitleText, const UTextBlock* ReferenceLabel)
	{
		UVerticalBox* Root = NewObject<UVerticalBox>(Outer);
		USpacer* Top = NewObject<USpacer>(Outer);
		Top->SetSize(FVector2D(1.0, 20.0));
		Root->AddChildToVerticalBox(Top);

		UTextBlock* Title = NewObject<UTextBlock>(Outer);
		Title->SetText(FText::FromString(TitleText));
		if (ReferenceLabel)
		{
			FSlateFontInfo Font = ReferenceLabel->GetFont();
			Font.Size = FMath::RoundToInt(static_cast<float>(Font.Size) * 1.3f);
			Title->SetFont(Font);
		}
		Title->SetColorAndOpacity(FSlateColor(AccentColor()));
		if (UVerticalBoxSlot* TitleSlot = Root->AddChildToVerticalBox(Title))
		{
			TitleSlot->SetPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
		}

		USizeBox* Rule = NewObject<USizeBox>(Outer);
		Rule->SetHeightOverride(2.0f);
		UImage* Bar = NewObject<UImage>(Outer);
		FLinearColor BarColor = AccentColor();
		BarColor.A = 0.55f;
		Bar->SetColorAndOpacity(BarColor);
		Rule->AddChild(Bar);
		if (UVerticalBoxSlot* RuleSlot = Root->AddChildToVerticalBox(Rule))
		{
			RuleSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 8.0f));
		}

		return Root;
	}

	//button with text
	UButton* MakeButton(UObject* Outer, const TCHAR* Label, const UTextBlock* ReferenceLabel, UTextBlock*& OutText)
	{
		UButton* Button = NewObject<UButton>(Outer);
		Button->SetBackgroundColor(AccentColor());
		OutText = NewObject<UTextBlock>(Outer);
		OutText->SetText(FText::FromString(Label));
		if (ReferenceLabel)
		{
			OutText->SetFont(ReferenceLabel->GetFont());
		}
		if (UPanelSlot* Content = Button->AddChild(OutText))
		{
			if (UButtonSlot* ContentSlot = Cast<UButtonSlot>(Content))
			{
				ContentSlot->SetPadding(FMargin(18.0f, 8.0f));
			}
		}
		return Button;
	}
}

//page opened
void UWinterConfigVisibility::NativeConstruct()
{
	Super::NativeConstruct();

	Rows.Reset();
	Decorations.Reset();
	ResetAskedAt = -100.0;
	bArranged = false;
	for (bool& bOpen : bListOpen)
	{
		bOpen = false;
	}
	FoldedKeys.Reset();
	LastAllWeathers.Reset();
	Searches = 0;
	SecondsSinceFind = FindInterval;

	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UWinterConfigVisibility::Update), UpdateInterval);
	}
}

//page closed
void UWinterConfigVisibility::NativeDestruct()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	Super::NativeDestruct();
}

//periodic update
bool UWinterConfigVisibility::Update(const float DeltaTime)
{
	const FProperties* PropertiesPtr = FindProperties(this);
	if (!PropertiesPtr)
	{
		return true;
	}
	const FProperties& Properties = *PropertiesPtr;

	//find missing rows
	SecondsSinceFind += DeltaTime;
	bool bMissing = false;
	for (const TPair<FString, TObjectPtr<UConfigProperty>>& Pair : Properties)
	{
		if (Pair.Value && Pair.Value->bHidden)
		{
			continue;
		}
		const FRow* Row = Rows.Find(Pair.Key);
		if (!Row || !Row->Widget.IsValid())
		{
			bMissing = true;
			break;
		}
	}
	if (bMissing && SecondsSinceFind >= FindInterval && Searches < MaxSearches)
	{
		SecondsSinceFind = 0.0f;
		++Searches;
		FindRows(Properties);
	}

	//arrange once
	if (!bArranged && !Rows.IsEmpty() && (!bMissing || Searches >= MaxSearches))
	{
		Arrange();
	}

	//Enable - everything gone
	const bool bEnabled = IsOn(Properties, EnabledKey);

	//hide + dim rows
	for (TPair<FString, FRow>& Pair : Rows)
	{
		UUserWidget* Widget = Pair.Value.Widget.Get();
		if (!Widget)
		{
			continue;
		}
		RecolourTree(Widget);

		const int32* List = FoldedKeys.Find(Pair.Key);
		const bool bShow = (Pair.Key == EnabledKey || bEnabled) && (!List || bListOpen[*List]);
		const ESlateVisibility Wanted = bShow ? Pair.Value.Shown : ESlateVisibility::Collapsed;
		if (Widget->GetVisibility() != Wanted)
		{
			Widget->SetVisibility(Wanted);
		}

		const float Opacity = (bShow && IsDimmed(Properties, Pair.Key)) ? DimOpacity : 1.0f;
		if (!FMath::IsNearlyEqual(Widget->GetRenderOpacity(), Opacity))
		{
			Widget->SetRenderOpacity(Opacity);
		}
	}

	//headers
	for (const TWeakObjectPtr<UWidget>& Decoration : Decorations)
	{
		UWidget* Widget = Decoration.Get();
		const ESlateVisibility Wanted = bEnabled ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
		if (Widget && Widget->GetVisibility() != Wanted)
		{
			Widget->SetVisibility(Wanted);
		}
	}

	RefreshResetButton();
	FollowAllSwitch(Properties);

	//open/closed arrows
	for (int32 Index = 0; Index < Lists; ++Index)
	{
		if (UTextBlock* Label = ListName[Index].Get())
		{
			FString Name = Label->GetText().ToString();
			Name.RemoveFromEnd(ClosedMark);
			Name.RemoveFromEnd(OpenMark);
			const FString Wanted = Name + (bListOpen[Index] ? OpenMark : ClosedMark);
			if (!Label->GetText().ToString().Equals(Wanted))
			{
				Label->SetText(FText::FromString(Wanted));
			}
		}
	}

	return true;
}

//match widgets to settings
void UWinterConfigVisibility::FindRows(const FProperties& Properties)
{
	TMap<const UObject*, FString> KeyOf;
	for (const TPair<FString, TObjectPtr<UConfigProperty>>& Pair : Properties)
	{
		if (Pair.Value)
		{
			KeyOf.Add(Pair.Value.Get(), Pair.Key);
		}
	}

	TArray<UUserWidget*> All;
	UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, All, UUserWidget::StaticClass(), /*TopLevelOnly*/ false);

	for (UUserWidget* Candidate : All)
	{
		if (!Candidate || !Candidate->GetClass()->GetName().Contains(TEXT("Widget_CP_Container")))
		{
			continue;
		}
		for (TFieldIterator<FObjectProperty> It(Candidate->GetClass()); It; ++It)
		{
			const UObject* Referenced = It->GetObjectPropertyValue_InContainer(Candidate);
			const FString* Key = Referenced ? KeyOf.Find(Referenced) : nullptr;
			if (!Key)
			{
				continue;
			}

			FRow& Row = Rows.FindOrAdd(*Key);
			if (Row.Widget.Get() != Candidate)
			{
				Row.Widget = Candidate;
				const ESlateVisibility Now = Candidate->GetVisibility();
				Row.Shown = Now == ESlateVisibility::Collapsed ? ESlateVisibility::Visible : Now;
			}
			break;
		}
	}
}

//reorder page
void UWinterConfigVisibility::Arrange()
{
	bArranged = true;

	//all rows must share one panel
	UPanelWidget* Panel = nullptr;
	for (const TPair<FString, FRow>& Pair : Rows)
	{
		const UUserWidget* Widget = Pair.Value.Widget.Get();
		UPanelWidget* Parent = Widget ? Widget->GetParent() : nullptr;
		if (!Parent)
		{
			continue;
		}
		if (!Panel)
		{
			Panel = Parent;
		}
		else if (Panel != Parent)
		{
			return;
		}
	}
	if (!Panel)
	{
		return;
	}

	//font of an existing label
	const UTextBlock* ReferenceLabel = nullptr;
	{
		const FRow* Enabled = Rows.Find(EnabledKey);
		const UUserWidget* LabelRow = Enabled ? Enabled->Widget.Get() : nullptr;
		for (const TPair<FString, FRow>& Pair : Rows)
		{
			if (LabelRow)
			{
				break;
			}
			LabelRow = Pair.Value.Widget.Get();
		}
		if (LabelRow && LabelRow->WidgetTree)
		{
			TArray<UWidget*> Inside;
			LabelRow->WidgetTree->GetAllWidgets(Inside);
			for (UWidget* Inner : Inside)
			{
				const UTextBlock* Text = Cast<UTextBlock>(Inner);
				if (Text && !Text->GetText().IsEmpty())
				{
					ReferenceLabel = Text;
					break;
				}
			}
		}
	}

	//remember slots
	const TArray<UWidget*> Existing = Panel->GetAllChildren();
	TMap<const UWidget*, TStrongObjectPtr<UPanelSlot>> OldSlots;
	for (UWidget* Child : Existing)
	{
		if (Child && Child->Slot)
		{
			OldSlots.Add(Child, TStrongObjectPtr<UPanelSlot>(Child->Slot));
		}
	}
	UPanelSlot* DefaultSlot = nullptr;
	for (const UWidget* Child : Existing)
	{
		if (const TStrongObjectPtr<UPanelSlot>* FirstSlot = OldSlots.Find(Child))
		{
			DefaultSlot = FirstSlot->Get();
			break;
		}
	}

	//new order
	UObject* Outer = Panel->GetOuter() ? Panel->GetOuter() : static_cast<UObject*>(this);
	TArray<UWidget*> Desired;
	TMap<const UWidget*, const UWidget*> SlotFrom;
	TMap<const UWidget*, int32> Indents;
	TSet<const UWidget*> Used;
	Decorations.Reset();
	FoldedKeys.Reset();
	for (const FItem& Item : Layout)
	{
		switch (Item.Kind)
		{
		case EKind::Row:
			if (const FRow* Found = Rows.Find(Item.Key))
			{
				if (UUserWidget* Widget = Found->Widget.Get())
				{
					UWidget* Placed = Widget;
					if (Item.Key == FString(EnabledKey))
					{
						//reset all button
						UHorizontalBox* Wrap = NewObject<UHorizontalBox>(Outer);
						if (UHorizontalBoxSlot* RowSlot = Wrap->AddChildToHorizontalBox(Widget))
						{
							RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
						}
						UTextBlock* Label = nullptr;
						UButton* Reset = MakeButton(Outer, TEXT("Reset everything"), ReferenceLabel, Label);
						Reset->OnClicked.AddDynamic(this, &UWinterConfigVisibility::HandleResetClicked);
						if (UHorizontalBoxSlot* ResetSlot = Wrap->AddChildToHorizontalBox(Reset))
						{
							ResetSlot->SetVerticalAlignment(VAlign_Center);
							ResetSlot->SetPadding(FMargin(12.0f, 0.0f, 6.0f, 0.0f));
						}
						ResetText = Label;
						SlotFrom.Add(Wrap, Widget);
						Placed = Wrap;
					}
					//indent list rows
					const int32 Level = FMath::Max(IndentOf(Item.Key), Item.List >= 0 ? 1 : 0);
					if (Level > 0)
					{
						Indents.Add(Placed, Level);
					}
					//click rolls the list down
					bool bAny = false;
					for (const FItem& Other : Layout)
					{
						bAny |= Item.Opens >= 0 && Other.List == Item.Opens && Rows.Contains(Other.Key);
					}
					if (bAny)
					{
						UButton* Body = MakeRowButton(Outer, Widget);
						if (Item.Opens == 0)
						{
							Body->OnClicked.AddDynamic(this, &UWinterConfigVisibility::HandleFlatListClicked);
						}
						else
						{
							Body->OnClicked.AddDynamic(this, &UWinterConfigVisibility::HandleWeatherListClicked);
						}
						ListName[Item.Opens] = Widget->WidgetTree ? Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("NameText"))) : nullptr;
						SlotFrom.Add(Body, Widget);
						//hidden while mod is off
						Decorations.Add(Body);
						Placed = Body;
					}
					Desired.Add(Placed);
					Used.Add(Widget);
					if (Item.List >= 0)
					{
						FoldedKeys.Add(Item.Key, Item.List);
					}
				}
			}
			break;

		case EKind::Header:
		{
			UWidget* Header = MakeHeader(Outer, Item.Key, ReferenceLabel);
			Desired.Add(Header);
			Decorations.Add(Header);
			break;
		}
		}
	}

	//the rest goes to the end
	for (UWidget* Child : Existing)
	{
		if (Child && !Used.Contains(Child))
		{
			Desired.Add(Child);
		}
	}

	//add in the new order
	Panel->ClearChildren();
	for (UWidget* Child : Desired)
	{
		const UWidget* From = SlotFrom.Contains(Child) ? SlotFrom[Child] : Child;
		const TStrongObjectPtr<UPanelSlot>* Old = OldSlots.Find(From);
		UPanelSlot* NewSlot = Panel->AddChild(Child, Old ? Old->Get() : DefaultSlot);
		if (const int32* Level = Indents.Find(Child))
		{
			if (UVerticalBoxSlot* VerticalSlot = Cast<UVerticalBoxSlot>(NewSlot))
			{
				FMargin Spacing = VerticalSlot->GetPadding();
				Spacing.Left += IndentPixels * static_cast<float>(*Level);
				VerticalSlot->SetPadding(Spacing);
			}
		}
	}

}

void UWinterConfigVisibility::RefreshResetButton()
{
	//reset confirm
	if (UTextBlock* Label = ResetText.Get())
	{
		const bool bAsking = FPlatformTime::Seconds() - ResetAskedAt <= ResetConfirmSeconds;
		const FString Wanted = bAsking ? TEXT("Click again to reset") : TEXT("Reset everything");
		if (!Label->GetText().ToString().Equals(Wanted))
		{
			Label->SetText(FText::FromString(Wanted));
		}
	}
}

//the lists, open or closed
void UWinterConfigVisibility::HandleFlatListClicked()
{
	bListOpen[0] = !bListOpen[0];
}

void UWinterConfigVisibility::HandleWeatherListClicked()
{
	bListOpen[1] = !bListOpen[1];
}

//reset everything to default
void UWinterConfigVisibility::HandleResetClicked()
{
	const double Now = FPlatformTime::Seconds();

	//first click only asks
	if (Now - ResetAskedAt > ResetConfirmSeconds)
	{
		ResetAskedAt = Now;
		return;
	}
	ResetAskedAt = -100.0;

	if (const FProperties* Properties = FindProperties(this))
	{
		for (const TPair<FString, TObjectPtr<UConfigProperty>>& Pair : *Properties)
		{
			if (UConfigProperty* Property = Pair.Value.Get())
			{
				Property->ResetToDefault();
				Property->MarkDirty();
				Property->OnPropertyValueChanged.Broadcast();
			}
		}
	}

	RefreshShownValues();
}

//update shown values
void UWinterConfigVisibility::RefreshShownValues()
{
	TArray<UUserWidget*> All;
	UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, All, UUserWidget::StaticClass(), /*TopLevelOnly*/ false);
	for (UUserWidget* Candidate : All)
	{
		UFunction* UpdateValue = (Candidate && Candidate->GetClass()->GetName().StartsWith(TEXT("Widget_CP_"))) ? Candidate->FindFunction(TEXT("UpdateValue")) : nullptr;
		if (UpdateValue && UpdateValue->NumParms == 0)
		{
			Candidate->ProcessEvent(UpdateValue, nullptr);
		}
	}
}

//switch all weathers
void UWinterConfigVisibility::FollowAllSwitch(const TMap<FString, TObjectPtr<UConfigProperty>>& Properties)
{
	const TObjectPtr<UConfigProperty>* Found = Properties.Find(AllWeathersKey);
	const UConfigPropertyBool* Switch = Found ? Cast<UConfigPropertyBool>(Found->Get()) : nullptr;
	if (!Switch)
	{
		return;
	}
	const bool bOn = Switch->Value;
	//only on a flip
	const bool bFlipped = LastAllWeathers.IsSet() && LastAllWeathers.GetValue() != bOn;
	LastAllWeathers = bOn;
	if (!bFlipped)
	{
		return;
	}

	for (const FItem& Item : Layout)
	{
		const TObjectPtr<UConfigProperty>* Row = (Item.Kind == EKind::Row && Item.List == 1) ? Properties.Find(Item.Key) : nullptr;
		UConfigPropertyBool* Property = Row ? Cast<UConfigPropertyBool>(Row->Get()) : nullptr;
		if (Property && Property->Value != bOn)
		{
			Property->Value = bOn;
			Property->MarkDirty();
			Property->OnPropertyValueChanged.Broadcast();
		}
	}
	RefreshShownValues();
}
