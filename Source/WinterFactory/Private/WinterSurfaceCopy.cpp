#include "WinterSurfaceCopy.h"

#include "WinterCore.h"
#include "Engine/TextureRenderTarget2D.h"
#include "FXRenderingUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShaderParameterMacros.h"
#include "TextureResource.h"

#include <atomic>

//after each base pass
class FWinterSurfaceView final : public FSceneViewExtensionBase
{
public:
	explicit FWinterSurfaceView(const FAutoRegister& AutoRegister)
		: FSceneViewExtensionBase(AutoRegister)
	{
	}

	//render thread only
	FTextureRenderTargetResource* Target = nullptr;

	//largest buffer seen: width, height, floats
	std::atomic<uint64> Wanted{0};

	virtual void PostRenderBasePassDeferred_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView, const FRenderTargetBindingSlots& RenderTargets,
		TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures) override
	{
		//only main views with decals (skip scene/reflection/planar captures)
		if (!InView.Family || !InView.Family->EngineShowFlags.Decals || InView.bIsSceneCapture || InView.bIsReflectionCapture || InView.bIsPlanarReflection)
		{
			return;
		}

		for (const FRenderTargetBinding& Binding : RenderTargets.Output)
		{
			FRDGTexture* Source = Binding.GetTexture();
			if (!Source || FCString::Strcmp(Source->Name, TEXT("GBufferA")) != 0)
			{
				continue;
			}

			const FIntPoint Size = Source->Desc.Extent;
			const EPixelFormat Format = Source->Desc.Format;
			Report(Size, Format);

			FRHITexture* Texture = Target ? Target->GetRenderTargetTexture().GetReference() : nullptr;
			if (!Texture || Texture->GetDesc().Format != Format || Texture->GetDesc().Extent.X < Size.X || Texture->GetDesc().Extent.Y < Size.Y)
			{
				return;
			}

			//only what this view drew, the buffers can be far bigger
			const FIntRect Rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(InView);
			if (Rect.Width() <= 0 || Rect.Height() <= 0 || Rect.Max.X > Size.X || Rect.Max.Y > Size.Y)
			{
				return;
			}

			FRDGTextureRef Destination = RegisterExternalTexture(GraphBuilder, Texture, TEXT("WinterSurfaceCopy"));
			GraphBuilder.UseInternalAccessMode(Destination);
			FRHICopyTextureInfo Copy;
			Copy.SourcePosition = FIntVector(Rect.Min.X, Rect.Min.Y, 0);
			Copy.DestPosition = Copy.SourcePosition;
			Copy.Size = FIntVector(Rect.Width(), Rect.Height(), 1);
			AddCopyTexturePass(GraphBuilder, Source, Destination, Copy);
			//decals sample it
			GraphBuilder.UseExternalAccessMode(Destination, ERHIAccess::SRVMask);
			return;
		}
	}

protected:
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
	{
		return true;
	}

private:
	void Report(const FIntPoint Size, const EPixelFormat Format)
	{
		const uint64 Before = Wanted.load();
		const uint64 Width = FMath::Max<uint64>(Before & 0xFFFFFF, Size.X);
		const uint64 Height = FMath::Max<uint64>((Before >> 24) & 0xFFFFFF, Size.Y);
		const uint64 Floats = Format == PF_FloatRGBA ? 1 : 0;
		Wanted.store(Width | (Height << 24) | (Floats << 48));
	}
};

FWinterSurfaceCopy::~FWinterSurfaceCopy()
{
	Stop();
}

void FWinterSurfaceCopy::Start()
{
	if (!View.IsValid())
	{
		View = FSceneViewExtensions::NewExtension<FWinterSurfaceView>();
	}
}

void FWinterSurfaceCopy::Stop()
{
	if (View.IsValid())
	{
		//release on the render thread
		ENQUEUE_RENDER_COMMAND(WinterSurfaceStop)([Held = View](FRHICommandListImmediate&)
		{
			Held->Target = nullptr;
		});
		View.Reset();
	}
	Target.Reset();
}

bool FWinterSurfaceCopy::Tick()
{
	if (!View.IsValid())
	{
		return false;
	}

	const uint64 Wanted = View->Wanted.load();
	const int32 Width = int32(Wanted & 0xFFFFFF);
	const int32 Height = int32((Wanted >> 24) & 0xFFFFFF);
	const ETextureRenderTargetFormat Format = (Wanted >> 48) != 0 ? RTF_RGBA16f : RTF_RGB10A2;
	if (Width <= 0 || Height <= 0)
	{
		return false;
	}

	UTextureRenderTarget2D* Current = Target.Get();
	if (Current && Current->SizeX >= Width && Current->SizeY >= Height && Current->RenderTargetFormat == Format)
	{
		return false;
	}

	//new target, not a resize
	UTextureRenderTarget2D* Fresh = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Fresh->RenderTargetFormat = Format;
	//nothing tagged before the first copy
	Fresh->ClearColor = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
	Fresh->bAutoGenerateMips = false;
	Fresh->Filter = TF_Nearest;
	Fresh->InitAutoFormat(Width, Height);
	Fresh->UpdateResourceImmediate(true);

	ENQUEUE_RENDER_COMMAND(WinterSurfaceTarget)([Held = View, Resource = Fresh->GameThread_GetRenderTargetResource()](FRHICommandListImmediate&)
	{
		Held->Target = Resource;
	});
	//old one released after
	Target.Reset(Fresh);
	return true;
}

UTexture* FWinterSurfaceCopy::GetTexture() const
{
	return Target.Get();
}
