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

	UFUNCTION()
	void HandleResetClicked();

	//one setting row
	struct FRow
	{
		TWeakObjectPtr<UUserWidget> Widget;
		ESlateVisibility Shown = ESlateVisibility::Visible;
	};

	TMap<FString, FRow> Rows;

	TArray<TWeakObjectPtr<UWidget>> Decorations;

	TWeakObjectPtr<UTextBlock> ResetText;
	double ResetAskedAt = -100.0;

	FTSTicker::FDelegateHandle TickerHandle;

	bool bArranged = false;
	int32 Searches = 0;
	float SecondsSinceFind = 0.0f;
};
