#include "WinterMoverSnow.h"
#include "WinterCore.h"
#include "Creature/FGCreature.h"
#include "FGCharacterPlayer.h"
#include "FGVehicle.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "UObject/UObjectHash.h"

namespace
{
	//melt / return time
	constexpr float MeltSeconds = 30.0f;
	constexpr float GainSeconds = 5.0f;

	//only the nearest things are followed
	constexpr double ListSeconds = 0.25;
	constexpr float RangeCm = 15000.0f;

	//cover rays
	constexpr double CoverSeconds = 0.5;
	constexpr float CoverLengthCm = WinterTuning::MoverRayLength;
	constexpr float CoverTiltDegrees = 35.0f;
	constexpr int32 CoverRays = 5;

	//bounding sphere in cm
	constexpr float MinRadiusCm = 50.0f;
	constexpr float MaxRadiusCm = 6000.0f;
}

float FWinterMoverSnow::CoverOf(UWorld& World, AActor& Thing, const FVector& Origin, const FVector& Extent)
{
	FCollisionQueryParams Params(FName(TEXT("WinterMoverCover")), false, &Thing);
	TArray<AActor*> Attached;
	Thing.GetAttachedActors(Attached);
	Params.AddIgnoredActors(Attached);

	const FVector Start = Origin + FVector(0.0f, 0.0f, Extent.Z + 10.0f);
	const float Tilt = FMath::DegreesToRadians(CoverTiltDegrees);
	int32 Blocked = 0;
	for (int32 Ray = 0; Ray < CoverRays; ++Ray)
	{
		FVector Direction(0.0f, 0.0f, 1.0f);
		if (Ray > 0)
		{
			const float Around = HALF_PI * float(Ray - 1);
			Direction = FVector(FMath::Sin(Tilt) * FMath::Cos(Around), FMath::Sin(Tilt) * FMath::Sin(Around), FMath::Cos(Tilt));
		}
		FHitResult Hit;
		if (World.LineTraceSingleByChannel(Hit, Start, Start + Direction * CoverLengthCm, ECC_Visibility, Params))
		{
			//movers are no roof
			const AActor* Over = Hit.GetActor();
			if (Over && !Over->IsA<APawn>() && !Over->IsA<AFGVehicle>())
			{
				++Blocked;
			}
		}
	}
	return float(Blocked) / float(CoverRays);
}

void FWinterMoverSnow::Update(UWorld& World, const FVector& CameraLocation, const float DeltaTime, UMaterialParameterCollectionInstance& Parameters, const bool bVehicles, const bool bCreatures, const bool bPlayers)
{
	const double Now = FPlatformTime::Seconds();

	//the nearest things
	if (Now >= NextList)
	{
		NextList = Now + ListSeconds;
		struct FNear
		{
			AActor* Thing;
			float DistanceSquared;
		};
		TArray<FNear> Found;
		const auto Consider = [&](UObject* Object)
		{
			AActor* Thing = Cast<AActor>(Object);
			if (Thing && IsValid(Thing) && Thing->GetWorld() == &World && !Thing->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
			{
				const float DistanceSquared = FVector::DistSquared(Thing->GetActorLocation(), CameraLocation);
				if (DistanceSquared < RangeCm * RangeCm)
				{
					Found.Add({ Thing, DistanceSquared });
				}
			}
		};
		if (bVehicles)
		{
			ForEachObjectOfClass(AFGVehicle::StaticClass(), Consider, true);
		}
		if (bCreatures)
		{
			ForEachObjectOfClass(AFGCreature::StaticClass(), Consider, true);
		}
		if (bPlayers)
		{
			ForEachObjectOfClass(AFGCharacterPlayer::StaticClass(), Consider, true);
		}
		Found.Sort([](const FNear& A, const FNear& B) { return A.DistanceSquared < B.DistanceSquared; });

		Nearest.Reset();
		for (int32 Index = 0; Index < Found.Num() && Index < Slots; ++Index)
		{
			Nearest.Add(Found[Index].Thing);
			States.FindOrAdd(Found[Index].Thing);
		}
		//forget far ones
		for (auto It = States.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid() || !Nearest.Contains(It.Key()))
			{
				It.RemoveCurrent();
			}
		}
	}

	//check cover
	for (const TWeakObjectPtr<AActor>& Key : Nearest)
	{
		AActor* Thing = Key.Get();
		FState* State = Thing ? States.Find(Key) : nullptr;
		if (!State)
		{
			continue;
		}
		if (Now >= State->NextCheck)
		{
			//(spread over time by the thing's id)
			State->NextCheck = Now + CoverSeconds * (0.75 + 0.5 * double(Thing->GetUniqueID() % 8) / 8.0);
			FVector Origin, Extent;
			Thing->GetActorBounds(false, Origin, Extent);
			//sphere moves with the thing
			State->Middle = Thing->GetActorTransform().InverseTransformPositionNoScale(Origin);
			State->Radius = FMath::Clamp(FMath::FloorToFloat(Extent.Size()) + 30.0f, MinRadiusCm, MaxRadiusCm);
			const float Cover = CoverOf(World, *Thing, Origin, Extent);
			State->Target = 1.0f - FMath::SmoothStep(0.2f, 0.8f, Cover);
			if (State->bNew)
			{
				//start with or without snow
				State->Amount = State->Target;
				State->bNew = false;
			}
		}
		const float Step = DeltaTime / (State->Target < State->Amount ? MeltSeconds : GainSeconds);
		State->Amount = FMath::Clamp(State->Target, State->Amount - Step, State->Amount + Step);
	}

	WriteSlots(Parameters);
}

void FWinterMoverSnow::WriteSlots(UMaterialParameterCollectionInstance& Parameters)
{
	if (Names.IsEmpty())
	{
		for (int32 Slot = 0; Slot < Slots; ++Slot)
		{
			Names.Add(FName(*FString::Printf(TEXT("MoverSlot%d"), Slot)));
		}
		Written.Init(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f), Slots);
		Written[0] = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);    //(differs, so the first call writes)
	}

	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		FLinearColor Value(0.0f, 0.0f, 0.0f, 0.0f);
		AActor* Thing = Nearest.IsValidIndex(Slot) ? Nearest[Slot].Get() : nullptr;
		const FState* State = Thing ? States.Find(Nearest[Slot]) : nullptr;
		if (Thing && State)
		{
			const FVector Origin = Thing->GetActorTransform().TransformPositionNoScale(State->Middle);
			Value = FLinearColor(Origin.X, Origin.Y, Origin.Z, State->Radius + 0.99f * State->Amount);
		}
		if (!Written[Slot].Equals(Value, 0.0f))
		{
			Written[Slot] = Value;
			Parameters.SetVectorParameterValue(Names[Slot], Value);
		}
	}
}

void FWinterMoverSnow::Clear(UMaterialParameterCollectionInstance* Parameters)
{
	States.Reset();
	Nearest.Reset();
	NextList = 0.0;
	if (Parameters && !Names.IsEmpty())
	{
		for (int32 Slot = 0; Slot < Slots; ++Slot)
		{
			Parameters->SetVectorParameterValue(Names[Slot], FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		}
	}
	Written.Reset();
	Names.Reset();
}
