#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Containers/Ticker.h"
#include "WinterConfigPage.generated.h"

class UButton;
class UConfigProperty;
class UPanelWidget;
class UTextBlock;

//settings page widget
UCLASS()
class WINTERFACTORY_API UWinterConfigVisibility : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:

	//periodic update
	bool Update(float DeltaTime);

	void FindRows(const TMap<FString, TObjectPtr<UConfigProperty>>& Properties);

	void Arrange();

	void RefreshResetButton();

	//sets all rows
	void FollowAllSwitch(const TMap<FString, TObjectPtr<UConfigProperty>>& Properties);

	//SML's rows read their values again
	void RefreshShownValues();

	UFUNCTION()
	void HandleResetClicked();

	//roll the lists down and up
	UFUNCTION()
	void HandleFlatListClicked();

	UFUNCTION()
	void HandleWeatherListClicked();

	//one setting row
	struct FRow
	{
		TWeakObjectPtr<UUserWidget> Widget;
		ESlateVisibility Shown = ESlateVisibility::Visible;
	};

	TMap<FString, FRow> Rows;

	TArray<TWeakObjectPtr<UWidget>> Decorations;

	TWeakObjectPtr<UTextBlock> ResetText;

	//row -> list
	static constexpr int32 Lists = 2;
	TMap<FString, int32> FoldedKeys;
	TWeakObjectPtr<UTextBlock> ListName[Lists];    //name on the list row
	bool bListOpen[Lists] = {};
	TOptional<bool> LastAllWeathers;    //last switch value
	double ResetAskedAt = -100.0;

	FTSTicker::FDelegateHandle TickerHandle;

	bool bArranged = false;
	int32 Searches = 0;
	float SecondsSinceFind = 0.0f;
};
