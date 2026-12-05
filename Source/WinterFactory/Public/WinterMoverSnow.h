#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UWorld;
class UMaterialParameterCollectionInstance;

//snow on vehicles, creatures, players
class FWinterMoverSnow
{
public:
	//same as MOVER_SLOTS in the generator
	static constexpr int32 Slots = 32;

	void Update(UWorld& World, const FVector& CameraLocation, float DeltaTime, UMaterialParameterCollectionInstance& Parameters, bool bVehicles, bool bCreatures, bool bPlayers);

	//everything back to full snow
	void Clear(UMaterialParameterCollectionInstance* Parameters);

private:
	struct FState
	{
		float Amount = 1.0f;
		float Target = 1.0f;
		double NextCheck = 0.0;
		bool bNew = true;     //starts at target
		//bounding sphere
		FVector Middle = FVector::ZeroVector;
		float Radius = 0.0f;
	};

	//0 = open, 1 = covered
	static float CoverOf(UWorld& World, AActor& Thing, const FVector& Origin, const FVector& Extent);
	void WriteSlots(UMaterialParameterCollectionInstance& Parameters);

	TMap<TWeakObjectPtr<AActor>, FState> States;
	TArray<TWeakObjectPtr<AActor>> Nearest;
	TArray<FLinearColor> Written;
	TArray<FName> Names;
	double NextList = 0.0;
};
