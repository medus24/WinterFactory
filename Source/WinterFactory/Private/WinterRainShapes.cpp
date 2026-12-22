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
	constexpr float ShapeGroupSize = 10000.0f;
	//no further square after this long: about one a frame
	constexpr double LookBudget = 0.0003;
	//a node this near a square's middle is searched: half a square + spare for shapes standing past their node
	constexpr double LookRoom = 0.5 * ShapeGroupSize + 1500.0;
	//shapes fetched from memory this many before they are read
	constexpr int32 FetchAhead = 16;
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
		const FVector2D To = FVector2D(Place.X + 0.5, Place.Y + 0.5) * ShapeGroupSize - Around;
		return FMath::Max(FMath::Abs(To.X), FMath::Abs(To.Y)) - 0.5 * ShapeGroupSize;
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
	const FIntPoint Middle(FMath::FloorToInt32(Around.X / ShapeGroupSize), FMath::FloorToInt32(Around.Y / ShapeGroupSize));
	const int32 Squares = FMath::CeilToInt32(Reach / ShapeGroupSize) + 1;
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
		return FVector2D::DistSquared(FVector2D(A.X + 0.5, A.Y + 0.5) * ShapeGroupSize, Around) > FVector2D::DistSquared(FVector2D(B.X + 0.5, B.Y + 0.5) * ShapeGroupSize, Around);
	});
}

bool FWinterRainShapes::Step(UWorld& Owner, const bool bAtOnce)
{
	if (Waiting.IsEmpty() && Uploads.IsEmpty() && !bChanged)
	{
		return false;
	}
	//a few copies a frame
	while (!Uploads.IsEmpty() && (bAtOnce || WinterAskFrame(EWinterWork::Shapes, WinterShare::ShapeCopy)))
	{
		if (Fill(Owner, Uploads[0]))
		{
			bChanged = true;
			if (!bAtOnce)
			{
				WinterUseFrame(WinterShare::ShapeCopy);
			}
		}
		Uploads.RemoveAt(0);
	}
	const FOcclusionShapeDataOctree* List = Waiting.IsEmpty() ? nullptr : FindList(Owner);
	if (!List)
	{
		Waiting.Reset();
	}
	const double Begun = FPlatformTime::Seconds();

	//report time spent on the way out
	struct FSpentGuard
	{
		double Start;
		~FSpentGuard() { WinterSpentTime(FPlatformTime::Seconds() - Start); }
	} SpentGuard{ Begun };

	while (!Waiting.IsEmpty() && (bAtOnce || FPlatformTime::Seconds() - Begun < LookBudget))
	{
		const FIntPoint Place = Waiting.Pop(EAllowShrinking::No);
		//change found
		if (Searching.Remove(Place) > 0 && Missing == 0)
		{
			continue;
		}
		bChanged |= LookAt(Owner, *List, Place);
	}

	//what was not found lies out of reach
	if (List && Waiting.IsEmpty())
	{
		Missing = 0;
	}
	if (!Waiting.IsEmpty() || !Uploads.IsEmpty())
	{
		return false;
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
	const FVector2D Middle = FVector2D(Place.X + 0.5, Place.Y + 0.5) * ShapeGroupSize;
	const auto Take = [&Found, &Here, &Place](const FRainOcclusionShapeData* Shape)
	{
		if (!Shape || FMath::FloorToInt32(Shape->Location.X / ShapeGroupSize) != Place.X || FMath::FloorToInt32(Shape->Location.Y / ShapeGroupSize) != Place.Y)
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
	};
	//the shapes lie scattered in memory: each is fetched while the ones before it are read
	const FRainOcclusionShapeData* Ahead[FetchAhead] = {};
	int32 Next = 0;
	//only nodes at the square
	List.FindElementsWithPredicate([&Middle](const auto Parent, auto, const FBoxCenterAndExtent& Node)
	{
		return Parent == static_cast<decltype(Parent)>(INDEX_NONE)
			|| (FMath::Abs(Node.Center.X - Middle.X) <= Node.Extent.X + LookRoom && FMath::Abs(Node.Center.Y - Middle.Y) <= Node.Extent.Y + LookRoom);
	},
	[&Take, &Ahead, &Next](auto, const FRainOcclusionShapeData* Shape)
	{
		FPlatformMisc::Prefetch(Shape);
		Take(Ahead[Next]);
		Ahead[Next] = Shape;
		Next = (Next + 1) % FetchAhead;
	});
	//the last ones
	for (int32 Index = 0; Index < FetchAhead; ++Index)
	{
		Take(Ahead[(Next + Index) % FetchAhead]);
	}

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

		//the game's list can change before the copy is filled
		FUpload& Upload = Uploads.AddDefaulted_GetRef();
		Upload.Source = Pair.Key;
		Upload.Place = Place;
		Upload.Sum = Pair.Value.Sum;
		Upload.Places.Reserve(Shapes.Num());
		for (const FRainOcclusionShapeData* Shape : Shapes)
		{
			Upload.Places.Emplace(FQuat(Shape->Rotation.Quaternion()), FVector(Shape->Location), FVector(Shape->Scale));
		}
	}
	return bAny;
}

bool FWinterRainShapes::Fill(UWorld& Owner, const FUpload& Upload)
{
	UInstancedStaticMeshComponent* Source = Upload.Source.Get();
	FGroup* Group = Source ? Groups.Find(FGroupKey(Source, Upload.Place)) : nullptr;
	if (!Group)
	{
		return false;
	}
	UInstancedStaticMeshComponent* Copy = Group->Copy.Get();
	if (!Copy)
	{
		Copy = MakeCopy(Owner, *Source, Upload.Place);
		if (!Copy)
		{
			return false;
		}
		Group->Copy = Copy;
	}

	Copy->ClearInstances();
	Copy->AddInstances(Upload.Places, /*bShouldReturnIndices*/ false, /*bWorldSpace*/ true);
	if (Copy->NumCustomDataFloats > 0)
	{
		//material offset
		for (int32 Index = 0; Index < Upload.Places.Num(); ++Index)
		{
			Copy->SetCustomDataValue(Index, 0, static_cast<float>(Upload.Places[Index].GetScale3D().Z), false);
		}
	}
	Copy->MarkRenderStateDirty();

	Group->Count = Upload.Places.Num();
	Group->Sum = Upload.Sum;
	return true;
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
	Copy->SetRelativeLocation(FVector((Place.X + 0.5) * ShapeGroupSize, (Place.Y + 0.5) * ShapeGroupSize, 0.0));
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
	Uploads.Reset();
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
