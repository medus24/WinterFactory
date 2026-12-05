#include "WinterRainShapes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FGRainOcclusionActor.h"
#include "GameFramework/Actor.h"
#include "Misc/Crc.h"
#include "UObject/UnrealType.h"
#include "WinterCore.h"

#if UE_BUILD_SHIPPING
//class size check
static_assert(sizeof(URainOcclusionWorldSubsystem) == 0x420, "URainOcclusionWorldSubsystem changed: check where its list of shapes is");
#endif

namespace
{
	//square size
	constexpr float GroupSize = 10000.0f;
	//time budget per frame
	constexpr double LookBudget = 0.001;
	//recheck radius
	constexpr double NearReach = 5000.0;
	//slow recheck
	constexpr int32 SlowEvery = 4;

	//private list behind DefaultMesh
	const FOcclusionShapeDataOctree* FindShapeList(const URainOcclusionWorldSubsystem& Occlusion)
	{
		const UClass* Class = URainOcclusionWorldSubsystem::StaticClass();
		const FProperty* Before = Class->FindPropertyByName(FName(WinterGame::RainShapeAnchorProperty));
		//wrong class size
		if (!Before || Class->GetPropertiesSize() != sizeof(URainOcclusionWorldSubsystem))
		{
			return nullptr;
		}
		const int32 Offset = Align(Before->GetOffset_ForInternal() + Before->GetSize(), 16);
		return reinterpret_cast<const FOcclusionShapeDataOctree*>(reinterpret_cast<const uint8*>(&Occlusion) + Offset);
	}
}

FWinterRainShapes::~FWinterRainShapes()
{
	Stop();
}

//null if unreadable
const FOcclusionShapeDataOctree* FWinterRainShapes::FindList(const UWorld& Owner)
{
	const URainOcclusionWorldSubsystem* Occlusion = Owner.GetSubsystem<URainOcclusionWorldSubsystem>();
	if (!Occlusion || !bAvailable)
	{
		return nullptr;
	}
	const FOcclusionShapeDataOctree* List = FindShapeList(*Occlusion);
	if (!List)
	{
		bAvailable = false;
		UE_LOG(LogWinterFactory, Warning, TEXT("Cover: the game's list of building shapes was not found: buildings only keep the snow off within 100 m"));
	}
	return List;
}

void FWinterRainShapes::Begin(UWorld& Owner, const FVector2D& Around, const double Reach, const bool bNear)
{
	const FOcclusionShapeDataOctree* List = FindList(Owner);
	if (!List)
	{
		Waiting.Reset();
		return;
	}
	const auto Off = [&Around](const FIntPoint& Place)
	{
		const FVector2D To = FVector2D(Place.X + 0.5, Place.Y + 0.5) * GroupSize - Around;
		return FMath::Max(FMath::Abs(To.X), FMath::Abs(To.Y)) - 0.5 * GroupSize;
	};
	for (auto It = Groups.CreateIterator(); It; ++It)
	{
		if (Off(It.Key().Value) > Reach)
		{
			if (UInstancedStaticMeshComponent* Copy = It.Value().Copy.Get())
			{
				Copy->DestroyComponent();
			}
			It.RemoveCurrent();
		}
	}
	for (auto It = Seen.CreateIterator(); It; ++It)
	{
		if (Off(It.Key()) > Reach)
		{
			It.RemoveCurrent();
		}
	}

	//count is cheap
	const int32 Now = List->mElementIDMap.Num();
	Missing += Now - Total;
	Total = Now;

	++Begins;
	bTold |= bNear;
	const bool bAround = bTold && Begins - ToldAt >= SlowEvery;
	if (bAround)
	{
		bTold = false;
		ToldAt = Begins;
	}

	TArray<FIntPoint> Slow;
	if (Begins % SlowEvery == 0 && !Seen.IsEmpty())
	{
		TArray<FIntPoint> All;
		Seen.GenerateKeyArray(All);
		Slow.Add(All[++Turn % All.Num()]);
	}

	Waiting.Reset();
	Searching.Reset();
	const FIntPoint Middle(FMath::FloorToInt32(Around.X / GroupSize), FMath::FloorToInt32(Around.Y / GroupSize));
	const int32 Squares = FMath::CeilToInt32(Reach / GroupSize) + 1;
	for (int32 Y = -Squares; Y <= Squares; ++Y)
	{
		for (int32 X = -Squares; X <= Squares; ++X)
		{
			const FIntPoint Place = Middle + FIntPoint(X, Y);
			const double Away = Off(Place);
			if (Away > Reach)
			{
				continue;
			}
			if (!Seen.Contains(Place) || (bAround && Away <= NearReach) || Slow.Contains(Place))
			{
				Waiting.Add(Place);
			}
			else if (Missing != 0)
			{
				Waiting.Add(Place);
				Searching.Add(Place);
			}
		}
	}
	Waiting.Sort([&Around](const FIntPoint& A, const FIntPoint& B)
	{
		return FVector2D::DistSquared(FVector2D(A.X + 0.5, A.Y + 0.5) * GroupSize, Around) > FVector2D::DistSquared(FVector2D(B.X + 0.5, B.Y + 0.5) * GroupSize, Around);
	});
}

bool FWinterRainShapes::Step(UWorld& Owner)
{
	if (Waiting.IsEmpty() && !bChanged)
	{
		return false;
	}
	const FOcclusionShapeDataOctree* List = Waiting.IsEmpty() ? nullptr : FindList(Owner);
	if (!List)
	{
		Waiting.Reset();
	}
	const double Begun = FPlatformTime::Seconds();
	while (!Waiting.IsEmpty() && FPlatformTime::Seconds() - Begun < LookBudget)
	{
		const FIntPoint Place = Waiting.Pop(EAllowShrinking::No);
		//change found
		if (Searching.Remove(Place) > 0 && Missing == 0)
		{
			continue;
		}
		bChanged |= LookAt(Owner, *List, Place);
	}

	if (!Waiting.IsEmpty())
	{
		return false;
	}
	//what was not found lies out of reach
	if (List)
	{
		Missing = 0;
	}
	const bool bDone = bChanged;
	bChanged = false;
	return bDone;
}

bool FWinterRainShapes::LookAt(UWorld& Owner, const FOcclusionShapeDataOctree& List, const FIntPoint& Place)
{
	//group the shapes
	struct FFound
	{
		TArray<const FRainOcclusionShapeData*> Shapes;
		uint64 Sum = 0;
	};
	TMap<UInstancedStaticMeshComponent*, FFound> Found;
	int32 Here = 0;
	const FVector2D Middle = FVector2D(Place.X + 0.5, Place.Y + 0.5) * GroupSize;
	//only nodes near the square
	List.FindElementsWithPredicate([&Middle](const auto Parent, auto, const FBoxCenterAndExtent& Node)
	{
		return Parent == static_cast<decltype(Parent)>(INDEX_NONE)
			|| (FMath::Abs(Node.Center.X - Middle.X) <= Node.Extent.X + GroupSize && FMath::Abs(Node.Center.Y - Middle.Y) <= Node.Extent.Y + GroupSize);
	},
	[&Found, &Here, &Place](auto, const FRainOcclusionShapeData* Shape)
	{
		if (!Shape || FMath::FloorToInt32(Shape->Location.X / GroupSize) != Place.X || FMath::FloorToInt32(Shape->Location.Y / GroupSize) != Place.Y)
		{
			return;
		}
		++Here;
		if (UInstancedStaticMeshComponent* Source = Shape->AssociatedInstanceComponent.Get())
		{
			FFound& Group = Found.FindOrAdd(Source);
			Group.Shapes.Add(Shape);
			//place, size, turn
			Group.Sum += FCrc::MemCrc32(&Shape->Location, 2 * sizeof(FVector3f) + sizeof(FRotator3f));
		}
	});

	//account for the change
	if (const int32* Before = Seen.Find(Place))
	{
		Missing -= Here - *Before;
	}
	Seen.Add(Place, Here);

	bool bAny = false;
	for (auto It = Groups.CreateIterator(); It; ++It)
	{
		if (It.Key().Value == Place && !Found.Contains(It.Key().Key.Get()))
		{
			if (UInstancedStaticMeshComponent* Copy = It.Value().Copy.Get())
			{
				Copy->DestroyComponent();
			}
			It.RemoveCurrent();
			bAny = true;
		}
	}

	for (const TPair<UInstancedStaticMeshComponent*, FFound>& Pair : Found)
	{
		const TArray<const FRainOcclusionShapeData*>& Shapes = Pair.Value.Shapes;
		FGroup& Group = Groups.FindOrAdd(FGroupKey(Pair.Key, Place));
		UInstancedStaticMeshComponent* Copy = Group.Copy.Get();
		if (Copy && Group.Count == Shapes.Num() && Group.Sum == Pair.Value.Sum)
		{
			continue;
		}
		if (!Copy)
		{
			Copy = MakeCopy(Owner, *Pair.Key, Place);
			if (!Copy)
			{
				continue;
			}
			Group.Copy = Copy;
		}

		TArray<FTransform> Places;
		Places.Reserve(Shapes.Num());
		for (const FRainOcclusionShapeData* Shape : Shapes)
		{
			Places.Emplace(FQuat(Shape->Rotation.Quaternion()), FVector(Shape->Location), FVector(Shape->Scale));
		}
		Copy->ClearInstances();
		Copy->AddInstances(Places, /*bShouldReturnIndices*/ false, /*bWorldSpace*/ true);
		if (Copy->NumCustomDataFloats > 0)
		{
			//material offset
			for (int32 Index = 0; Index < Shapes.Num(); ++Index)
			{
				Copy->SetCustomDataValue(Index, 0, Shapes[Index]->Scale.Z, false);
			}
		}
		Copy->MarkRenderStateDirty();

		Group.Count = Shapes.Num();
		Group.Sum = Pair.Value.Sum;
		bAny = true;
	}
	return bAny;
}

//capture only
UInstancedStaticMeshComponent* FWinterRainShapes::MakeCopy(UWorld& Owner, const UInstancedStaticMeshComponent& Source, const FIntPoint& Place)
{
	AActor* Actor = Holder.Get();
	if (!Actor)
	{
		FActorSpawnParameters Parameters;
		Parameters.ObjectFlags |= RF_Transient;
		Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Actor = Owner.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
		if (!Actor)
		{
			return nullptr;
		}
		USceneComponent* Root = NewObject<USceneComponent>(Actor, NAME_None, RF_Transient);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Holder = Actor;
	}

	UInstancedStaticMeshComponent* Copy = NewObject<UInstancedStaticMeshComponent>(Actor, NAME_None, RF_Transient);
	Copy->SetStaticMesh(Source.GetStaticMesh());
	for (int32 Index = 0; Index < Source.GetNumMaterials(); ++Index)
	{
		Copy->SetMaterial(Index, Source.GetMaterial(Index));
	}
	Copy->SetNumCustomDataFloats(Source.NumCustomDataFloats);
	Copy->BoundsScale = Source.BoundsScale;
	Copy->SetMobility(EComponentMobility::Movable);
	Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Copy->SetCanEverAffectNavigation(false);
	Copy->SetCastShadow(false);
	Copy->SetVisibleInSceneCaptureOnly(true);
	Copy->bAffectDistanceFieldLighting = false;
	Copy->bAffectDynamicIndirectLighting = false;
	Copy->bVisibleInRayTracing = false;
	Copy->bVisibleInReflectionCaptures = false;
	Copy->bVisibleInRealTimeSkyCaptures = false;
	Copy->bReceivesDecals = false;
	Copy->SetupAttachment(Actor->GetRootComponent());
	Copy->SetRelativeLocation(FVector((Place.X + 0.5) * GroupSize, (Place.Y + 0.5) * GroupSize, 0.0));
	Copy->RegisterComponent();
	return Copy;
}

void FWinterRainShapes::ShowIn(USceneCaptureComponent2D& Capture) const
{
	Capture.ShowOnlyComponents.Reset();
	Capture.ShowOnlyActors.Reset();
	if (AActor* Actor = Holder.Get())
	{
		Capture.ShowOnlyActors.Add(Actor);
	}
}

void FWinterRainShapes::Stop()
{
	AActor* Actor = Holder.Get();
	const UWorld* Owner = Actor ? Actor->GetWorld() : nullptr;
	if (Owner && !Owner->bIsTearingDown)
	{
		Actor->Destroy();
	}
	Holder.Reset();
	Groups.Reset();
	Waiting.Reset();
	Searching.Reset();
	Seen.Reset();
	Total = 0;
	Missing = 0;
	Begins = 0;
	ToldAt = 0;
	Turn = 0;
	bTold = false;
	bChanged = false;
	bAvailable = true;
}
