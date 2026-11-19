#pragma once
#include "CoreMinimal.h"
struct FSlateBrush { std::string Name; };
struct FSlateDynamicImageBrush : FSlateBrush {};
template <class T> struct TSharedPtr
{
	std::shared_ptr<T> P;
	T* Get() const { return P.get(); }
	bool IsValid() const { return static_cast<bool>(P); }
};
struct FGTUILogo
{
	TSharedPtr<FSlateDynamicImageBrush> Brush;
	float Aspect = 1.0f;
	bool IsValid() const { return Brush.IsValid() && Aspect > 0.0f; }
};
class FGTUILogos
{
public:
	FGTUILogo CesiumReversed, BentleyWhite, CesiumWhite;
	bool bLoaded = false;
};
