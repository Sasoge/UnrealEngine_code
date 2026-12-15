// [DeferredToon] Presentation-only layout for the existing volume properties.
#pragma once

#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"

class FDeferredToonVolumeDetails : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};

class FDeferredToonClassPaletteDetails : public IPropertyTypeCustomization
{
public:
    static TSharedRef<IPropertyTypeCustomization> MakeInstance() { return MakeShared<FDeferredToonClassPaletteDetails>(); }
    virtual void CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Header,
        IPropertyTypeCustomizationUtils& Utils) override;
    virtual void CustomizeChildren(TSharedRef<IPropertyHandle> Handle, IDetailChildrenBuilder& Children,
        IPropertyTypeCustomizationUtils& Utils) override;
};
