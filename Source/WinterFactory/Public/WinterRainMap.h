#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "WinterRainShapes.h"

class UMaterialInterface;
class UMaterialParameterCollection;
class USceneCaptureComponent2D;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;
class UWorld;

//snow cover from the game's rain maps
class WINTERFACTORY_API FWinterRainMap
{
public:
	~FWinterRainMap();

	//active check
	bool IsRunning() const { return bRunning; }

	//start
	void Start(UWorld& InWorld);

	//stop
	void Stop();

	//the world just loaded: the first cover is built at once
	void AfterLoad() { bLoading = true; }

	//range in cm
	void Update(float Range);

	//building shapes changed
	void MarkShapesChanged() { bShapesStale = true; bRoofShapesDirty = true; }

	//flake textures
	UTexture* GetRoofMap() const;
	UTexture* GetTerrainMap() const;

	//ground snow textures
	UTexture* GetWideMap() const;
	UTexture* GetGroundTile(int32 Index) const;

private:
	//only fills while it rains (or when moved/dirty/heartbeat)
	void FillRoofMap(UWorld& Owner, const FVector& Where);

	//cached rain subsystem + reflection handles
	UObject* GetRainRendering(const UWorld& Owner);
	void EnsureRainReflection(UClass* Class);
	bool ReadRainCached(UObject& Rain, float& OutIntensity);
	bool WriteRainCached(UObject& Rain, UWorld& Owner, float Intensity);

	//the game's capture of that map
	void FindCapture(UWorld& Owner);

	//the baked tile around a place
	void FindTerrainTile(UWorld& Owner, const FVector& Where);

	//the four tiles around the player
	void FindGroundTiles(UWorld& Owner, const FVector& Where);

	//false = no tile there
	bool LookUpTile(const FVector& Where, UTexture2D*& OutTile, FVector2D& OutCentre, float& OutCell, float& OutSpan, UTexture2D*& OutEmpty) const;

	//wide picture camera
	void UpdateWideMap(UWorld& Owner, const FVector& Where, float Range);
	bool EnsureWideCapture(UWorld& Owner, const USceneCaptureComponent2D& Game);

	//one map per frame
	bool RunJobs(float DeltaTime);

	//where the maps lie, for the materials
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	bool bRunning = false;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TWeakObjectPtr<USceneCaptureComponent2D> Capture;
	TWeakObjectPtr<AActor> TerrainManager;

	TWeakObjectPtr<AActor> WideActor;
	TWeakObjectPtr<USceneCaptureComponent2D> WideCapture;
	TStrongObjectPtr<UTextureRenderTarget2D> WideTarget;
	bool bWideStale = true;

	//all building shapes
	FWinterRainShapes Shapes;
	bool bShapesStale = true;
	bool bRecheck = false;                //after loading
	bool bLoading = false;                //nothing rationed yet

	//four tiles, +x bit 0, +y bit 1
	TStrongObjectPtr<UTexture2D> GroundTiles[4];
	FVector2D GroundCorner = FVector2D::ZeroVector;
	float GroundCell = 0.0f;
	float GroundSpan = 0.0f;

	TStrongObjectPtr<UTexture2D> TerrainTile;
	FVector2D TerrainCentre = FVector2D::ZeroVector;
	float TerrainCell = 0.0f;
	float TerrainSpan = 0.0f;

	int32 Updates = 0;
	bool bWarned = false;
	bool bFillDue = false;       //the game's building map is to be filled
	bool bRoofShapesDirty = true;
	bool bFillLocationValid = false;
	FVector LastFillLocation = FVector::ZeroVector;
	double LastFillTime = -100.0;
	float WideRange = 0.0f;      //0 = not asked yet
	FTSTicker::FDelegateHandle JobHandle;
	FDelegateHandle PostTickHandle;

	//cached reflection handles (reset on Stop)
	TWeakObjectPtr<UObject> CachedRainSubsystem;
	TWeakObjectPtr<UClass> CachedRainClass;
	class UFunction* CachedRainIntensityFn = nullptr;
	class UFunction* CachedSetRainIntensityFn = nullptr;
	const class FObjectPropertyBase* CachedSetRainContextProp = nullptr;
	const class FFloatProperty* CachedSetRainValueProp = nullptr;

	mutable TWeakObjectPtr<UClass> CachedTerrainClass;
	mutable class UFunction* CachedTerrainLookupFn = nullptr;
	mutable const class FFloatProperty* CachedTerrainCellProp = nullptr;
	mutable const class FFloatProperty* CachedTerrainOverProp = nullptr;
	mutable const class FObjectProperty* CachedTerrainEmptyProp = nullptr;
	mutable const class FStructProperty* CachedTerrainFromProp = nullptr;
	mutable const class FStructProperty* CachedTerrainCentreProp = nullptr;
	mutable const class FObjectProperty* CachedTerrainResultProp = nullptr;

	//MPC dirty cache
	bool bMpcPushed = false;
	FLinearColor LastRoofCentre = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor LastRoofAxes = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor LastTerrain = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor LastWide = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor LastGrid = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
};
