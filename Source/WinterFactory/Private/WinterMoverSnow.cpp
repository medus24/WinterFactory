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
	//things looked at per frame, so a full list does not cast at once
	constexpr int32 CoverPerFrame = 4;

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

FWinterMoverSnow::~FWinterMoverSnow()
{
	Unbind();
}

void FWinterMoverSnow::Unbind()
{
	if (PostTickHandle.IsValid())
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
		PostTickHandle.Reset();
	}
}

void FWinterMoverSnow::OnPostActorTick(UWorld* TickedWorld, ELevelTick /*TickType*/, const float /*DeltaSeconds*/)
{
	UMaterialParameterCollectionInstance* Parameters = Target.Get();
	if (Parameters && TickedWorld && TickedWorld == World.Get())
	{
		WriteSlots(*Parameters);
	}
}

void FWinterMoverSnow::Update(UWorld& InWorld, const FVector& CameraLocation, const float DeltaTime, UMaterialParameterCollectionInstance& Parameters, const bool bVehicles, const bool bCreatures, const bool bPlayers)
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
		const auto ConsiderActor = [&](AActor* Thing)
		{
			if (Thing && IsValid(Thing) && Thing->GetWorld() == &InWorld && !Thing->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
			{
				const float DistanceSquared = FVector::DistSquared(Thing->GetActorLocation(), CameraLocation);
				if (DistanceSquared < RangeCm * RangeCm)
				{
					Found.Add({ Thing, DistanceSquared });
				}
			}
		};
		if (ActorCache)
		{
			if (bVehicles)
			{
				for (const TWeakObjectPtr<AFGVehicle>& Weak : ActorCache->GetVehicles())
				{
					ConsiderActor(Weak.Get());
				}
			}
			if (bCreatures)
			{
				for (const TWeakObjectPtr<AFGCreature>& Weak : ActorCache->GetCreatures())
				{
					ConsiderActor(Weak.Get());
				}
			}
			if (bPlayers)
			{
				for (const TWeakObjectPtr<AFGCharacterPlayer>& Weak : ActorCache->GetPlayers())
				{
					ConsiderActor(Weak.Get());
				}
			}
		}
		else
		{
			const auto Consider = [&](UObject* Object) { ConsiderActor(Cast<AActor>(Object)); };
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
	int32 Checked = 0;
	for (const TWeakObjectPtr<AActor>& Key : Nearest)
	{
		AActor* Thing = Key.Get();
		FState* State = Thing ? States.Find(Key) : nullptr;
		if (!State)
		{
			continue;
		}
		if (Now >= State->NextCheck && Checked < CoverPerFrame)
		{
			++Checked;
			//(spread over time by the thing's id)
			State->NextCheck = Now + CoverSeconds * (0.75 + 0.5 * double(Thing->GetUniqueID() % 8) / 8.0);
			FVector Origin, Extent;
			Thing->GetActorBounds(false, Origin, Extent);
			//sphere moves with the thing
			State->Middle = Thing->GetActorTransform().InverseTransformPositionNoScale(Origin);
			State->Radius = FMath::Clamp(FMath::FloorToFloat(Extent.Size()) + 30.0f, MinRadiusCm, MaxRadiusCm);
			const float Cover = CoverOf(InWorld, *Thing, Origin, Extent);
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

	World = &InWorld;
	Target = &Parameters;
	if (!PostTickHandle.IsValid())
	{
		PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWinterMoverSnow::OnPostActorTick);
	}
}

void FWinterMoverSnow::WriteSlots(UMaterialParameterCollectionInstance& Parameters)
{
	const FLinearColor None(0.0f, 0.0f, 0.0f, 0.0f);
	if (Names.IsEmpty())
	{
		for (const TCHAR* Kind : { TEXT("MoverSlot"), TEXT("MoverPlace"), TEXT("MoverTurn") })
		{
			for (int32 Slot = 0; Slot < Slots; ++Slot)
			{
				Names.Add(FName(*FString::Printf(TEXT("%s%d"), Kind, Slot)));
			}
		}
		//(differs from any value, so the first call writes all)
		Written.Init(FLinearColor(-1.0f, -1.0f, -1.0f, -1.0f), Names.Num());
	}

	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		FLinearColor Values[3] = { None, None, None };
		const AActor* Thing = Nearest.IsValidIndex(Slot) ? Nearest[Slot].Get() : nullptr;
		const FState* State = Thing ? States.Find(Nearest[Slot]) : nullptr;
		if (Thing && State)
		{
			const FVector Origin = Thing->GetActorTransform().TransformPositionNoScale(State->Middle);
			const FVector Place = Thing->GetActorLocation();
			const FQuat Turn = Thing->GetActorQuat();
			Values[0] = FLinearColor(Origin.X, Origin.Y, Origin.Z, State->Radius + 0.99f * State->Amount);
			Values[1] = FLinearColor(Place.X, Place.Y, Place.Z, 0.0f);
			Values[2] = FLinearColor(Turn.X, Turn.Y, Turn.Z, Turn.W);
		}
		for (int32 Kind = 0; Kind < 3; ++Kind)
		{
			const int32 At = Kind * Slots + Slot;
			if (!Written[At].Equals(Values[Kind], 0.0f))
			{
				Written[At] = Values[Kind];
				Parameters.SetVectorParameterValue(Names[At], Values[Kind]);
			}
		}
	}
}

void FWinterMoverSnow::Clear(UMaterialParameterCollectionInstance* Parameters)
{
	Unbind();
	States.Reset();
	Nearest.Reset();
	NextList = 0.0;
	if (Parameters)
	{
		for (const FName& Name : Names)
		{
			Parameters->SetVectorParameterValue(Name, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		}
	}
	World.Reset();
	Target.Reset();
	Written.Reset();
	Names.Reset();
}
