#pragma once

#include "CoreMinimal.h"

class AActor;
class UInstancedStaticMeshComponent;
class USceneCaptureComponent2D;
class UWorld;

struct FOcclusionShapeDataOctree;

//copies the game's building shapes for the wide picture
class WINTERFACTORY_API FWinterRainShapes
{
public:
	~FWinterRainShapes();

	//queue squares to look at
	void Begin(UWorld& Owner, const FVector2D& Around, double Reach, bool bNear);
	bool IsBusy() const { return !Waiting.IsEmpty() || !Uploads.IsEmpty(); }

	//true when a changed look is done; bAtOnce: all of it in this call
	bool Step(UWorld& Owner, bool bAtOnce);

	//look at every square again
	void Forget() { Seen.Reset(); }

	//false = list unreadable
	bool IsAvailable() const { return bAvailable; }

	//let a capture see the copies
	void ShowIn(USceneCaptureComponent2D& Capture) const;

	void Stop();

private:
	//shapes of one square
	struct FGroup
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Copy;
		int32 Count = 0;
		uint64 Sum = 0;
	};
	using FGroupKey = TPair<TWeakObjectPtr<UInstancedStaticMeshComponent>, FIntPoint>;

	//changed group waiting for its copy
	struct FUpload
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Source;
		FIntPoint Place;
		TArray<FTransform> Places;
		uint64 Sum;
	};

	const FOcclusionShapeDataOctree* FindList(const UWorld& Owner);

	//true if the copy was filled
	bool Fill(UWorld& Owner, const FUpload& Upload);

	//true if a group went away
	bool LookAt(UWorld& Owner, const FOcclusionShapeDataOctree& List, const FIntPoint& Place);

	//an empty mesh component like the game's
	UInstancedStaticMeshComponent* MakeCopy(UWorld& Owner, const UInstancedStaticMeshComponent& Source, const FIntPoint& Place);

	TMap<FGroupKey, FGroup> Groups;
	TArray<FUpload> Uploads;              //copies still to fill, nearest first
	TArray<FIntPoint> Waiting;            //squares still to look at, nearest last
	TSet<FIntPoint> Searching;            //only searched for the change
	TMap<FIntPoint, int32> Seen;          //squares and their shape count
	int32 Total = 0;                      //shapes in the whole list
	int32 Missing = 0;                    //unaccounted change
	int32 Begins = 0;
	int32 ToldAt = 0;                     //last near recheck
	bool bTold = false;                   //change not looked at yet
	int32 Turn = 0;                       //the square the slow look is at
	bool bChanged = false;
	TWeakObjectPtr<AActor> Holder;
	bool bAvailable = true;
};
