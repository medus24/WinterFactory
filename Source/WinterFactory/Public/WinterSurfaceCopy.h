#pragma once

#include "CoreMinimal.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/StrongObjectPtr.h"

class FWinterSurfaceView;
class UTexture;

//surface layer copy before decals
class FWinterSurfaceCopy
{
public:
	~FWinterSurfaceCopy();

	//copy every frame from now on
	void Start();
	void Stop();

	//true if the texture changed
	bool Tick();

	//none until size is known
	UTexture* GetTexture() const;

private:
	TSharedPtr<FWinterSurfaceView, ESPMode::ThreadSafe> View;
	TStrongObjectPtr<UTextureRenderTarget2D> Target;
};
