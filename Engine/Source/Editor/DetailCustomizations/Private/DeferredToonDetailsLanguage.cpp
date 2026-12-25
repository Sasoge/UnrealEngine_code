// [DeferredToon] Scoped editor metadata translations. No assets or enum values are changed.
#include "DeferredToonDetailsLanguage.h"
#include "DeferredToonDebugViews.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace DeferredToonDetailsLanguage
{
namespace
{
    constexpr const TCHAR* ConfigSection = TEXT("DeferredToon.AuthoringUI");
    TMap<FString, TOptional<FString>> OriginalMetadata;

    // [DeferredToon] Cache original text, including missing keys, so English and
    // module shutdown restore exactly the native metadata. Paths avoid stale pointers.
    template <typename T>
    void Translate(T* Owner, const TCHAR* Key, const TCHAR* Chinese, bool bChinese)
    {
        if (!Owner) { return; }
        const FString CacheKey = Owner->GetPathName() + TEXT(":") + Key;
        TOptional<FString>* Original = OriginalMetadata.Find(CacheKey);
        if (!Original)
        {
            Original = &OriginalMetadata.Add(CacheKey, Owner->HasMetaData(Key)
                ? TOptional<FString>(Owner->GetMetaData(Key)) : TOptional<FString>());
        }
        if (bChinese) { Owner->SetMetaData(Key, Chinese); }
        else if (Original->IsSet()) { Owner->SetMetaData(Key, *Original->GetValue()); }
        else { Owner->RemoveMetaData(Key); }
    }
    struct FPropertyText { const TCHAR* Name; const TCHAR* Label; const TCHAR* Tip; };
    void TranslateProperties(UStruct* Owner, TConstArrayView<FPropertyText> Texts, bool bChinese)
    {
        if (!Owner) { return; }
        for (const FPropertyText& Text : Texts)
        {
            FProperty* Property = FindFProperty<FProperty>(Owner, Text.Name);
            Translate(Property, TEXT("DisplayName"), Text.Label, bChinese);
            Translate(Property, TEXT("ToolTip"), Text.Tip, bChinese);
        }
    }
    struct FEnumText { const TCHAR* Name; const TCHAR* Label; };
    void TranslateEnum(const TCHAR* Path, TConstArrayView<FEnumText> Texts, bool bChinese)
    {
        UEnum* Enum = FindObject<UEnum>(nullptr, Path);
        if (!Enum) { return; }
        for (const FEnumText& Text : Texts)
        {
            const int32 Index = Enum->GetIndexByNameString(Text.Name);
            if (Index == INDEX_NONE) { continue; }
            const FString Prefix = Enum->GetNameStringByIndex(Index);
            Translate(Enum, *(Prefix + TEXT(".DisplayName")), Text.Label, bChinese);
            Translate(Enum, *(Prefix + TEXT(".ToolTip")), Text.Label, bChinese);
        }
    }
}

bool IsChinese()
{
    bool bChinese = FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName() == TEXT("zh");
    GConfig->GetBool(ConfigSection, TEXT("Chinese"), bChinese, GEditorPerProjectIni);
    return bChinese;
}

void SetChinese(bool bChinese)
{
    GConfig->SetBool(ConfigSection, TEXT("Chinese"), bChinese, GEditorPerProjectIni);
    GConfig->Flush(false, GEditorPerProjectIni);
    Apply(bChinese);
}

void Apply(bool bChinese)
{
    UClass* Component = FindObject<UClass>(nullptr, TEXT("/Script/Engine.DeferredToonVolumeComponent"));
    const FPropertyText Properties[] = {
        {TEXT("SharedShadingProfile"), TEXT("共享着色资产"), TEXT("多个盒体共用完整着色配置。空值使用本地参数；范围、混合、优先级和调试仍属于各自盒体。")},
        {TEXT("Composition"), TEXT("合成方式"), TEXT("区域模式：同一共享资产合并覆盖，取最大权重，不重复叠色。不同风格由最高优先级决定，同级使用稳定排序。边缘弱化淡回底层叠加结果或原画面，不混合另一种区域风格。区域在传统叠加盒体之后合成；纹理使用共享世界坐标。未引用资产的盒体各自独立。")},
        {TEXT("bOverrideDistanceTiers"), TEXT("统一控制距离层级"), TEXT("勾选后，所有引用此资产的区域盒体共用下方设置。取消勾选恢复各盒体本地设置。顺序叠加不参与距离分层。")},
        {TEXT("DistanceTierMode"), TEXT("距离层级模式"), TEXT("合成方式选区域划分后可用。继承使用关卡距离资产或控制台设置；关闭始终保留近景细节；自动按相机到可见表面的距离切换；固定让整个区域使用指定层级。控制台强制层级优先。")},
        {TEXT("MiddleStartMeters"), TEXT("中景起始距离"), TEXT("从相机到表面的距离，单位为米。超过此距离进入中景。")},
        {TEXT("FarStartMeters"), TEXT("远景起始距离"), TEXT("单位为米。实际取值至少为中景起始距离。")},
        {TEXT("SilhouetteStartMeters"), TEXT("剪影起始距离"), TEXT("单位为米。实际取值至少为远景起始距离。")},
        {TEXT("FixedDistanceTier"), TEXT("固定层级"), TEXT("在此区域始终使用所选层级。")},
        {TEXT("RegionTextureOrigin"), TEXT("区域纹理世界原点"), TEXT("区域模式的公共纹理中心，单位厘米。移动盒体只改变覆盖范围，不移动纹理；传统叠加仍使用盒体局部映射。")},
        {TEXT("RegionTextureRotation"), TEXT("区域纹理世界旋转"), TEXT("区域模式的公共投影方向，同时用于 2D 三平面和 3D 纹理。与盒体旋转无关。")},
        {TEXT("RegionTextureSize"), TEXT("区域纹理世界尺寸"), TEXT("区域模式中纹理平铺为 1 时的单次重复尺寸，单位厘米。2D 纹理循环；3D 体纹理以世界原点为中心覆盖此范围，范围外钳制边缘。")},
        {TEXT("ScreenSpaceAOMode"), TEXT("实时 AO 模式"), TEXT("非 Lumen 视图使用原生 SSAO。关闭、强度为 0 或输入不可用时，沿用天光 AO 设置。55 查看原始输入，51 查看分档遮罩。")},
        {TEXT("ScreenSpaceAOThreshold"), TEXT("实时 AO 阈值"), TEXT("可见度低于阈值时压暗。提高阈值会扩大暗区。阈值相同的稳定硬边遮罩共享计算与历史。")},
        {TEXT("ScreenSpaceAOStrength"), TEXT("实时 AO 强度"), TEXT("控制已调色的直接和间接漫反射向 AO 目标色混合的比例。0.35 表示暗区保留 65% 的漫反射，不影响高光、反射和自发光。")},
        {TEXT("ScreenSpaceAOColorWeight"), TEXT("实时 AO 配色权重"), TEXT("0 保留原来的黑色压暗。1 使用材质阴影目标色与最深暗色之间的分档配色。实际混合比例由实时 AO 强度控制。")},
        {TEXT("ScreenSpaceAODeepColor"), TEXT("实时 AO 最深暗色"), TEXT("最暗档各材质共用的接触阴影目标色。最亮档沿用材质的阴影目标色，中间档自动插值。限制亮度以免暗处变亮。")},
        {TEXT("MaterialOcclusionMode"), TEXT("材质 AO 模式"), TEXT("材质环境遮蔽输入形成的独立艺术遮蔽层，作用于调色后的直接与间接漫反射，以及直接高光（包括材质高光目标色）。间接强度为 0 时仍可用。不经过实时 AO 滤波或历史累计。原生 GI 和反射中已有的材质 AO 保留，启用后可能叠加压暗。不支持的表面不压暗。14/15/16 查看原始值、实际衰减、有效性。")},
        {TEXT("MaterialOcclusionStrength"), TEXT("材质 AO 强度"), TEXT("0 不添加材质遮蔽；1 完整使用材质灰度或二分遮罩压暗漫反射和直接高光。高光选区与档位不变。不会移除原生 GI 中已有的材质 AO，也不压暗环境镜面反射和自发光。")},
        {TEXT("MaterialOcclusionThreshold"), TEXT("材质 AO 阈值"), TEXT("材质 AO 小于阈值时判为遮蔽，等于阈值时无遮挡。增大阈值扩大范围。明暗分界没有软过渡，遮蔽强度决定暗部亮度。")},
        {TEXT("bEnabled"), TEXT("启用风格化盒体"), TEXT("启用或停用此盒体的风格化效果。")},
        {TEXT("OutputMode"), TEXT("输出模式"), TEXT("直接光调色：处理原生有效直接漫反射；独立重组：输出色板与可选材质底色。整体染色与输入层预览用于辅助调试。")},
        {TEXT("BlendWeight"), TEXT("效果强度"), TEXT("0 保留原画面；1 在盒体内部完整应用效果。")},
        // [DeferredToon] Keep new authoring controls bilingual.
        // [DeferredToon] Compact direct-highlight controls.
        {TEXT("bEnableOutline"), TEXT("启用描边"), TEXT("在盒体着色后绘制深度轮廓和所选风格化层的边界。勾选基础色交界可以描出印刷文字和图案。")},
        {TEXT("OutlineColor"), TEXT("描边颜色"), TEXT("使用 TSR 时，遮罩经时域重建后在后处理末尾叠加显示线性墨色；完整覆盖处纯黑不再被曝光、泛光或色调映射抬亮。其他抗锯齿方式沿用旧合成路径。")},
        {TEXT("AdditionalOutlineSources"), TEXT("附加描边来源"), TEXT("选择基础色或风格化着色层的交界。")},
        {TEXT("OutlineRealtimeAOStrength"), TEXT("实时 AO 描边强度"), TEXT("只调整实时 AO 来源的描边，包含备用的天光二分遮蔽。沿用总描边的颜色和线宽，不改变色块本身或材质 AO。")},
        {TEXT("bStabilizeOutlines"), TEXT("稳定描边"), TEXT("主时域抗锯齿前的短历史重投影及邻域限制。关闭此项不会关闭主 TSR 的遮罩重建，也不会冻结持续变化的 AO 或倒影。")},
        {TEXT("OutlineBaseColorWidth"), TEXT("基础色描边线宽"), TEXT("基础色交界的线宽，单位为显示像素。零关闭此来源。")},
        {TEXT("OutlineBaseColorInkStrength"), TEXT("基础色墨色强度"), TEXT("1 保持原覆盖。提高时墨色集中在交界较暗的一侧，线宽继续控制采样半径。")},
        {TEXT("OutlineBaseColorContrast"), TEXT("基础色色差阈值"), TEXT("提高阈值可忽略轻微磨损和底纹。")},
        {TEXT("OutlineTextureContrast"), TEXT("纹理边缘对比度"), TEXT("阴影纹理相邻 RGB 的相对差异阈值；提高以忽略细碎纹理。")},
        {TEXT("OutlineWidth"), TEXT("线宽"), TEXT("目标线宽为 0～4 个显示像素。基础色交界有独立线宽，小于 1 时按像素覆盖比例显示。")},
        {TEXT("OutlineOpacity"), TEXT("描边强度"), TEXT("0 关闭描边，1 完整应用；盒体羽化和混合强度仍会影响线条。")},
        {TEXT("bOutlineSilhouette"), TEXT("物体轮廓"), TEXT("沿深度不连续处的前景内侧绘制。不检测共面 Actor 编号或法线贴图细节。")},
        {TEXT("bOutlineDiffuseBands"), TEXT("明暗色块交界"), TEXT("比较实际直接漫反射档位标签；同配置档位合并，不描绘盒体边框。")},
        {TEXT("OutlineDepthThreshold"), TEXT("深度容差"), TEXT("排除连续坡度后检测相对逆深度差；增大以忽略较小的深度变化。")},
        {TEXT("DirectSpecularStyle"), TEXT("高光方式"), TEXT("原生：保留原有路径。硬边档位按原生有效直接高光选区。有高光颜色节点时，从已合成但无直接高光的表面颜色插值到材质目标色；满权重时目标色覆盖整个合成表面。无节点时保留盒体加法高光。")},
        {TEXT("DirectSpecularBands"), TEXT("高光档位"), TEXT("最多 8 档，按阈值排序，相同阈值取后项。低于最低阈值或完全无光时为 0；空数组回退到单档。有材质高光颜色节点时，档位值是从无高光表面到目标色的插值比例；无节点时是加法高光亮度。档位边界保持硬边。")},
        {TEXT("DirectSpecularThreshold"), TEXT("高光范围阈值"), TEXT("对去预曝光后的实际直接光高光亮度做硬阈值判断。越高范围越小；零光照不会产生高光。不是归一化值，粗糙度、法线、视角及光源仍决定形状。视图 31 查看遮罩。")},
        {TEXT("DirectSpecularColorMode"), TEXT("无材质节点时的配色来源"), TEXT("仅用于没有有效高光颜色节点的材质。材质与灯光颜色保留原生高光 RGB 比例；固定颜色使用盒体颜色。有节点时直接使用材质目标色，包括黑色，不改变选区。")},
        {TEXT("DirectSpecularColor"), TEXT("无材质节点时的染色 / 替换色"), TEXT("仅用于无高光颜色节点的材质：染色原生高光或作为固定加法颜色。有节点时忽略此项。两条路径最终都经过 UE 曝光与色调映射。")},
        {TEXT("DirectSpecularIntensity"), TEXT("高光强度"), TEXT("有材质颜色节点时，插值权重为档位值乘强度并限制到 0～1：0 保留无直接高光的表面；1 按原档位插值；大于 1 会让低档更快到达目标色。无节点时缩放加法高光亮度。不改变原生选区。")},
        {TEXT("bOverrideEmissive"), TEXT("独立调整自发光"), TEXT("将材质自发光从其他光照中分出，保留其他光照为 0 时仍可显示。不透明/遮罩和 Nanite 的传统材质可用，包括 Unlit；不改变材质对 Lumen GI 和倒影的发光贡献。")},
        {TEXT("EmissiveIntensity"), TEXT("自发光强度"), TEXT("0 去除已提取的可见自发光；1 保留原始 HDR 颜色和强度。不重复乘底色或灯光颜色，后续曝光和 Bloom 仍生效。透明、水、天空、Hair、独立 SSS 与 Substrate 暂不支持。")},
        {TEXT("bOverrideIndirectSpecular"), TEXT("独立调整环境镜面反射"), TEXT("从其他光照中分出支持的原生环境镜面反射，单独控制。保留其他光照为 0 时仍可添加倒影。无有效数据时沿用原合成；视图 81 可检查可用范围。不会恢复原生材质主动屏蔽的反射。")},
        {TEXT("IndirectSpecularIntensity"), TEXT("反射强度"), TEXT("0 去除分离出的环境反射；1 保留原始贡献。不受间接漫反射、漫反射 AO 及保留其他光照参数控制，保留材质/F0 与倒影颜色，仍经过 UE 曝光和色调映射。")},
        {TEXT("ReflectionStyle"), TEXT("倒影风格"), TEXT("亮暗二分：亮部保留本帧模糊后的原 RGB，暗部使用可调颜色，阈值只控制区域。旧多档模式按固定亮度分档；原生保持原输出。处理已导出的反射结果，不重新计算楼房着色，不修改 Lumen GI。83/84 预览颜色和明暗区域。")},
        {TEXT("ReflectionDetailRadius"), TEXT("细节简化半径"), TEXT("分档前滤波半径，单位为输入渲染像素。0 关闭滤波，建议从 2 开始。限制跨越接收表面深度、法线、粗糙度、标签和明显颜色边界；没有倒影中物体的几何信息，不能完美保留其轮廓。半径过大会丢失细线。")},
        {TEXT("bStabilizeReflections"), TEXT("稳定倒影分档"), TEXT("先稳定连续反射亮度，再用换档滞回保持硬边。表面、颜色或运动变化较大时放弃历史，不复用最终场景颜色，不修改 Lumen GI。关闭可对照旧版逐帧分档。增加一个处理 Pass 和每视图/每盒体历史纹理；85 查看历史接受范围。")},
        {TEXT("ReflectionBandCount"), TEXT("倒影亮度档数"), TEXT("2～8 个硬边亮度档位，包含零档。按亮度平方根等距划分，给暗色更多层次。保留色相，所以不是固定数量的 RGB 颜色；后续抗锯齿与画面混合仍可能软化边缘。")},
        {TEXT("ReflectionBandRange"), TEXT("顶档亮度"), TEXT("去预曝光后的反射线性亮度上限，建议先用 1。倒影偏弱、全部落入零档时调低；增大则拉开各档阈值。反射强度在选档后作用，不改变档位选择；最终仍经过曝光和色调映射。")},
        {TEXT("ReflectionTwoToneThreshold"), TEXT("倒影明暗阈值"), TEXT("模糊并去除预曝光后的倒影内容亮度阈值，在水面 Fresnel/F0 响应之前判断，避免视角反射强弱造成移动分界。HDR 内容的阈值可超过 1。提高会扩大暗部；亮部保留模糊后的原颜色与亮度，不会被拉到固定亮度。开启稳定时边界存在换档滞回。")},
        {TEXT("ReflectionDarkColor"), TEXT("倒影暗部颜色"), TEXT("倒影内容的暗部替换颜色，输出时乘接收表面的反射响应；亮部保留本帧模糊后的原 RGB。清漆或缺失判定数据的像素保留原生反射。最终仍受反射强度、接收遮罩、曝光和色调映射影响；缺失或为零的反射不额外涂色。")},
        {TEXT("bOnlyTaggedReflections"), TEXT("仅保留 ToonReflection 组件的反射"), TEXT("支持网格组件和投射贴花的组件标签 ToonReflection。水渍贴花请标记 DecalComponent，地面网格不要标记；按贴花透明度确定覆盖范围。Actor 标签无效。未标记建筑仍可出现在倒影中，直接高光不受影响。适用于不透明/遮罩延迟渲染接收表面；不支持的路径保持原合成。视图 82 查看合并覆盖，灰色表示贴花部分透明。")},
        {TEXT("bOverrideIndirectDiffuse"), TEXT("独立调整间接漫反射"), TEXT("从其他光照中分出支持的 Lumen 或动态天光漫反射。不改变直接光档位；不支持的像素沿用原合成。")},
        {TEXT("IndirectDiffuseIntensity"), TEXT("强度"), TEXT("1 保留原始强度；0 去除已分离的间接漫反射。设为 0 时，独立二分 AO 仍可压暗直接漫反射。")},
        {TEXT("IndirectDiffuseColor"), TEXT("颜色 / 亮部颜色"), TEXT("严格二分时为固定亮色；原有调色时为线性空间乘色或替换色。颜色替换为 0 时白色为中性；最后仍经过 UE 曝光和色调映射。")},
        {TEXT("IndirectDiffuseColorReplaceWeight"), TEXT("颜色替换"), TEXT("0 对原生间接漫反射乘色；1 替换为指定颜色（包括零间接光表面）。材质底色影响只作用于替换部分。")},
        // [DeferredToon] Sky occlusion is optional and has a compact collapsed section.
        {TEXT("IndirectDiffuseStyle"), TEXT("着色方式"), TEXT("原有调色保留乘色与替换；严格二分只输出亮、暗两种颜色，不保留档内原生亮度渐变。")},
        {TEXT("IndirectDiffuseThreshold"), TEXT("明暗阈值"), TEXT("对去预曝光的间接漫反射亮度做硬切换，先于作者强度。遮蔽二分模式使用 AO 前光照分档，最后再施加独立 AO；其他遮蔽模式保持原调整顺序。数据含材质颜色，深色材质可能进入暗档；零光照始终为暗档。不是归一化数值，可大于 1。")},
        {TEXT("IndirectDiffuseDarkColor"), TEXT("暗部颜色"), TEXT("严格二分的固定暗色；上方颜色作为亮色。不乘材质底色，不应用颜色替换或旧天光渐变染色；最终仍经过 UE 曝光与抗锯齿。")},
        {TEXT("IndirectOcclusionMode"), TEXT("天光 AO 模式"), TEXT("调整普通动态天光的综合遮蔽。实时 AO 生效时优先使用实时 AO。材质遮蔽保持独立，Lumen GI 保留原生遮蔽。")},
        {TEXT("IndirectOcclusionStrength"), TEXT("天光 AO 强度"), TEXT("遮蔽二分：在调色和分档后独立压暗直接与间接漫反射，1 使遮蔽区的漫反射归零，0 移除该 AO。间接强度或保留其他光照为 0、关闭间接调色时仍生效。高光、环境反射和自发光不乘此 AO。统一强度仍只调整原生间接光：1 保留原生 AO，0 恢复遮蔽前间接光。无有效 AO 数据时不压暗。")},
        {TEXT("IndirectOcclusionThreshold"), TEXT("天光 AO 阈值"), TEXT("原生 AO 可见度低于阈值时进入遮蔽区，等于阈值为无遮挡。值越高遮蔽区越大。只把 AO 分成两档；先恢复 AO 前间接光，经过调色或分档后对直接与间接漫反射一起施加遮蔽。视图 51 查看黑白分区。")},
        {TEXT("bOverrideSkyOcclusion"), TEXT("独立调整天光遮蔽"), TEXT("先启用独立调整间接漫反射。仅支持普通动态 SkyLight；Lumen 和不支持的像素保持原结果。")},
        {TEXT("SkyOcclusionStrength"), TEXT("遮蔽强度"), TEXT("1 保留原生遮蔽；0 恢复局部 AO、弯曲法线和遮蔽染色应用前的天光漫反射。保留云遮蔽，不改变直接光阴影。")},
        {TEXT("SkyOcclusionColor"), TEXT("遮蔽颜色"), TEXT("遮蔽区域的线性替换色，只改变间接漫反射，不给直接光和反射染色。最终仍经过曝光与色调映射。")},
        {TEXT("SkyOcclusionColorReplaceWeight"), TEXT("颜色替换"), TEXT("0 保留间接光调色结果；1 按原生综合遮蔽程度和遮蔽强度混入遮蔽颜色。无遮挡处不变。")},
        {TEXT("OtherLightingWeight"), TEXT("保留其他光照"), TEXT("只控制未单独调整的剩余光照。独立自发光、间接漫反射、环境镜面反射和硬边直接高光使用各自参数，即使此项为 0 仍可显示；1 保留其余原生贡献。这会影响最终看到的色板颜色。")},
        {TEXT("bUseLightBands"), TEXT("启用多档明暗"), TEXT("支持 2～8 档。关闭或不足两档时使用二分阈值。")},
        {TEXT("EffectiveLightThreshold"), TEXT("二分受光阈值"), TEXT("二分模式的受光分界。多档模式使用每档受光下限；调试视图 23、24、25 仍使用这个二分参考阈值。")},
        {TEXT("LightBands"), TEXT("明暗档位"), TEXT("前 8 项按受光下限排序；下限相同则后项优先。至少两项。数组标题为“受光下限 / 档位值”。")},
        {TEXT("LightBandColorCurve"), TEXT("多档色板曲线"), TEXT("在各档“档位值”处取色。直接光调色留空时亮档跟随灯色；独立重组留空时混合亮暗端点。单档自定义色优先。")},
        {TEXT("LightingColorCurve"), TEXT("亮部端点曲线"), TEXT("独立重组取时间 1 的颜色，留空为白色。没有多档色板时用于生成中间档颜色。整体染色模式使用整条曲线。")},
        {TEXT("ShadowColorCurve"), TEXT("暗部端点曲线"), TEXT("只取时间 1 的颜色，留空为黑色。没有多档色板时与亮部端点混合生成中间档颜色。")},
        {TEXT("LitColorReplaceWeight"), TEXT("亮部颜色替换"), TEXT("0：原生直接漫反射乘目标色；1：用目标色替换。中间档按档位值混合亮暗替换权重。亮部曲线留空仍提供白色。")},
        {TEXT("ShadowColorReplaceWeight"), TEXT("暗部颜色替换"), TEXT("0：原生直接漫反射乘目标色；1：用目标色替换，包括完全无光区域。")},
        {TEXT("bSeparateBaseColorWeights"), TEXT("分开控制亮暗部固有色"), TEXT("只改变直接漫反射。关闭时，两侧默认沿用材质底色影响。分类列表可独立覆盖默认值。")},
        {TEXT("LitBaseColorWeight"), TEXT("亮部固有色保留"), TEXT("0 使用光源和档位配色，1 完整乘入材质底色。")},
        {TEXT("ShadowBaseColorWeight"), TEXT("暗部固有色保留"), TEXT("作用于最暗档的替换颜色。0 使用目标色，1 完整乘入材质底色。")},
        {TEXT("bInferMaterialClasses"), TEXT("推断未标记的材质"), TEXT("未指定类别时，按双面植被、皮肤着色模型和金属度推断。建筑和道路需在材质中标记。")},
        {TEXT("MaterialResponses"), TEXT("分类响应"), TEXT("直接光调色和卡通重组可用。每项替代该类的亮暗权重，重复类别以后项为准。未列出者沿用默认。")},
        {TEXT("BaseColorWeight"), TEXT("材质底色影响"), TEXT("0 使用纯目标颜色；1 将替换颜色或纹理乘以材质底色。只影响替换部分。")},
        {TEXT("ShadowTexture"), TEXT("阴影纹理（2D）"), TEXT("在盒体局部空间进行三平面映射。多档模式由各档的阴影纹理影响控制；二分模式影响暗部。")},
        {TEXT("ShadowTextureWeight"), TEXT("纹理混合强度"), TEXT("将纹理 RGB 混入目标颜色，并乘以纹理 Alpha 和每档纹理影响。")},
        {TEXT("ShadowTextureTiling"), TEXT("纹理平铺"), TEXT("盒体投影中的重复次数；三平面投影避免侧面拉伸。")},
        {TEXT("ShadowTextureOffset"), TEXT("纹理偏移"), TEXT("三个投影方向共用的 UV 偏移。")},
        {TEXT("ShadowTextureVariation"), TEXT("去重复覆盖率"), TEXT("同一纹理按两组缩放、旋转和偏移采样，比较亮度后保留较亮的完整颜色。0 使用原采样；1 全部取较亮样本；中间值只控制稳定的低频区域覆盖，不插值颜色，也不做三色归并。全透明样本不能覆盖有效颜色。不改变各明暗档位的纹理影响范围，最多增加三次纹理采样。")},
        {TEXT("ShadowTextureSecondaryScale"), TEXT("第二层相对平铺"), TEXT("第二次采样相对主纹理的平铺倍率；建议使用非整数，如 1.37。越大图案越小。")},
        {TEXT("ShadowTextureSecondaryRotation"), TEXT("第二层旋转角度"), TEXT("第二次采样在每个盒体投影平面内的旋转角度，默认 37 度。图案固定在盒体空间，不随相机转动。")},
        {TEXT("ShadowColorVolume"), TEXT("阴影体积纹理（3D）"), TEXT("可选三维颜色纹理，在盒体局部空间采样。")},
        {TEXT("ShadowColorVolumeWeight"), TEXT("体积纹理混合强度"), TEXT("控制三维纹理对目标颜色的影响，多档模式还会乘以每档阴影纹理影响。")},
        {TEXT("BoxExtent"), TEXT("盒体半尺寸"), TEXT("局部空间的半尺寸，单位为厘米。物体或组件缩放也会影响实际范围。")},
        {TEXT("EdgeFalloff"), TEXT("边缘羽化"), TEXT("控制盒体边缘与原画面的过渡范围。")},
        {TEXT("FalloffCurve"), TEXT("边缘羽化曲线"), TEXT("自定义盒体边缘过渡形状。")},
        {TEXT("Priority"), TEXT("重叠优先级"), TEXT("数值较大的盒体先收集、先处理；后处理的盒体仍可与之前结果混合。")},
        {TEXT("ObjectID"), TEXT("稳定排序编号"), TEXT("自动生成的稳定编号，用于优先级相同时的排序，不是着色参数。")},
        {TEXT("ToonShadowThreshold"), TEXT("艺术阴影覆盖阈值"), TEXT("独立艺术阴影通道达到该阈值时强制选择暗部，多档模式选择第一档。")},
        {TEXT("DebugView"), TEXT("缓冲视图预览"), TEXT("局部调试视图。跟随全局使用遥控器或控制台；当前输出显示输出模式结果。22 显示所选明暗档位。")},
        {TEXT("StyleSource"), TEXT("分层来源"), TEXT("选择风格资产、盒体内的输入层，或停用实验分层。")},
        {TEXT("StyleProfile"), TEXT("分层风格资产"), TEXT("复用数据资产中配置的 RT 输入层，用于实验分层预览。")},
        {TEXT("StyleLayers"), TEXT("输入层列表"), TEXT("直接在盒体中配置 RT 输入层，用于实验分层预览。")},
    };
    TranslateProperties(Component, Properties, bChinese);
    TranslateProperties(FindObject<UClass>(nullptr, TEXT("/Script/Engine.DeferredToonShadingProfile")), Properties, bChinese);
    UScriptStruct* Band = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.DeferredToonLightBand"));
    const FPropertyText BandProperties[] = {
        {TEXT("MinResponse"), TEXT("受光下限"), TEXT("进入此档的最小受光量，包含等号。按下限排序，第一档从 0 开始。")},
        {TEXT("Value"), TEXT("档位值"), TEXT("0 代表最暗端，1 代表最亮端。用于色板采样、调试显示和亮暗替换权重插值，不直接乘最终颜色。")},
        {TEXT("bOverrideColor"), TEXT("使用自定义颜色"), TEXT("为此档指定独立颜色，优先于色板曲线和端点混合。")},
        {TEXT("Color"), TEXT("自定义颜色"), TEXT("此档使用的线性颜色，之后仍经过曝光和色调映射。")},
        {TEXT("ShadowMappingWeight"), TEXT("阴影纹理影响"), TEXT("该档接受 2D/3D 阴影纹理的程度，与档位值独立；另乘全局纹理混合强度。")},
    };
    TranslateProperties(Band, BandProperties, bChinese);
    const FPropertyText SpecularBandProperties[] = {
        {TEXT("MinHighlight"), TEXT("进入阈值"), TEXT("去预曝光后的原生直接高光亮度下限，包含等号。数值越高，进入此档的区域越小。")},
        {TEXT("OutputLevel"), TEXT("档位值 / 插值比例"), TEXT("有材质高光颜色节点：0 为无直接高光的着色结果，1 为材质目标色，中间值插值。无节点：加法高光亮度。再乘高光强度；选档仍是硬边，无软渐变。")},
    };
    TranslateProperties(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.DeferredToonSpecularBand")), SpecularBandProperties, bChinese);
    const FPropertyText ResponseProperties[] = {
        {TEXT("MaterialClass"), TEXT("材质类别"), TEXT("匹配材质图中的 Toon Material Class 输出。")},
        {TEXT("LitBaseColorWeight"), TEXT("亮部固有色保留"), TEXT("非最暗档乘入的材质底色比例。")},
        {TEXT("ShadowBaseColorWeight"), TEXT("暗部固有色保留"), TEXT("最暗档乘入的材质底色比例。")},
        {TEXT("ShadowTintWeight"), TEXT("阴影目标色权重"), TEXT("0 沿用盒体，1 使用此类别目标色，随后仍可叠加阴影纹理。")},
        {TEXT("ShadowTint"), TEXT("阴影目标色"), TEXT("先作用于最暗档，随后可由分类曲线和独立档位色覆盖。")},
        {TEXT("BandPalette"), TEXT("分类档位配色"), TEXT("启用明暗分档后生效。按受光下限排序，首尾固定，隐藏的过渡档保留设置。")},
    };
    TranslateProperties(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.DeferredToonMaterialResponse")), ResponseProperties, bChinese);
    const FPropertyText ClassPaletteProperties[] = {
        {TEXT("Curve"), TEXT("分类配色曲线"), TEXT("按各档的档位值采样线性 RGB，覆盖全局配色和原阴影目标色。留空时沿用原配色。")},
        {TEXT("CurveWeight"), TEXT("曲线权重"), TEXT("0 保留原配色，1 使用分类曲线。各档可以单独覆盖。")},
        {TEXT("Overrides"), TEXT("独立档位色"), TEXT("首尾固定，中间档按受光下限从低到高排列。")},
    };
    TranslateProperties(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.DeferredToonClassPalette")), ClassPaletteProperties, bChinese);
    const FPropertyText ClassBandProperties[] = {
        {TEXT("bOverride"), TEXT("覆盖此档颜色"), TEXT("勾选后按权重覆盖分类曲线或原配色。")},
        {TEXT("Color"), TEXT("目标色"), TEXT("此档的线性颜色，之后仍参与材质、灯色和阴影纹理计算。")},
        {TEXT("Weight"), TEXT("目标色权重"), TEXT("0 沿用下层配色，1 完全采用此档目标色。")},
    };
    TranslateProperties(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.DeferredToonClassBandOverride")), ClassBandProperties, bChinese);
    const FEnumText MaterialClasses[] = {
        {TEXT("Default"), TEXT("0 默认")}, {TEXT("Building"), TEXT("1 建筑")}, {TEXT("Road"), TEXT("2 道路")},
        {TEXT("Vegetation"), TEXT("3 植被")}, {TEXT("Metal"), TEXT("4 金属")}, {TEXT("Skin"), TEXT("5 皮肤")}, {TEXT("Custom"), TEXT("6 自定义")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonMaterialClass"), MaterialClasses, bChinese);
    const FPropertyText LayerProperties[] = {
        {TEXT("InputId"), TEXT("输入缓冲"), TEXT("选择此层采样的渲染缓冲。")},
        {TEXT("Channel"), TEXT("采样通道"), TEXT("选择 RGB、单通道或亮度。")},
        {TEXT("Operation"), TEXT("混合方式"), TEXT("将本层与已有层结果相乘、相加或替换。")},
        {TEXT("bInvert"), TEXT("反转"), TEXT("反转采样值。")},
        {TEXT("Weight"), TEXT("层权重"), TEXT("控制此输入层的作用强度。")},
    };
    TranslateProperties(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.DeferredToonStyleInputLayer")), LayerProperties, bChinese);
    if (Component)
    {
        Translate(Component, TEXT("ToolTip"), TEXT("在盒体范围内进行风格化处理：选择输出模式、划分明暗、设置配色，再按需添加纹理。展开盒体范围与混合可调整作用区域。"), bChinese);
        Translate(FindFProperty<FProperty>(Component, TEXT("LightBands")), TEXT("TitleProperty"), TEXT("下限 {MinResponse} / 档位 {Value}"), bChinese);
        UFunction* Four = Component->FindFunctionByName(TEXT("ApplyFourLightBands"));
        Translate(Four, TEXT("DisplayName"), TEXT("重置为四档"), bChinese);
        Translate(Four, TEXT("ToolTip"), TEXT("用四档预设替换当前档位数组并启用多档。保留其他配色及输出设置，支持撤销。"), bChinese);
        UFunction* Two = Component->FindFunctionByName(TEXT("UseTwoBandCompatibility"));
        Translate(Two, TEXT("DisplayName"), TEXT("切换为二分"), bChinese);
        Translate(Two, TEXT("ToolTip"), TEXT("关闭多档但保留已有档位数组，支持撤销。"), bChinese);
    }
    const FEnumText Enum0[] = {
        {TEXT("NativeComposite"), TEXT("整体染色（高级）")},
        {TEXT("Replace"), TEXT("输入层预览")},
        {TEXT("ToonRecompose"), TEXT("独立重组")},
        {TEXT("DirectLightGrade"), TEXT("直接光调色")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonVolumeOutputMode"), Enum0, bChinese);
    const FEnumText DistanceModes[] = {
        {TEXT("Inherit"), TEXT("继承关卡设置")}, {TEXT("Disabled"), TEXT("关闭（保留近景细节）")},
        {TEXT("Automatic"), TEXT("自动（按表面距离）")}, {TEXT("Fixed"), TEXT("固定层级")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonDistanceMode"), DistanceModes, bChinese);
    const FEnumText DistanceTiers[] = {
        {TEXT("Near"), TEXT("近景")}, {TEXT("Middle"), TEXT("中景")},
        {TEXT("Far"), TEXT("远景")}, {TEXT("Silhouette"), TEXT("剪影")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonDistanceTier"), DistanceTiers, bChinese);
    const FEnumText Compositions[] = {
        {TEXT("OrderedOverlay"), TEXT("顺序叠加（旧模式）")},
        {TEXT("Region"), TEXT("区域划分（合并同风格）")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonVolumeComposition"), Compositions, bChinese);
    const FEnumText IndirectStyles[] = {
        {TEXT("ColorGrade"), TEXT("原有调色")},
        {TEXT("TwoTone"), TEXT("严格二分（无渐变）")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonIndirectDiffuseStyle"), IndirectStyles, bChinese);
    const FEnumText OutlineSources[] = {
        {TEXT("Highlight"), TEXT("直接高光")}, {TEXT("ShadowTexture"), TEXT("阴影装饰纹理")},
        {TEXT("MaterialAO"), TEXT("材质 AO")}, {TEXT("RealtimeAO"), TEXT("实时 AO")},
        {TEXT("IndirectDiffuse"), TEXT("间接漫反射")}, {TEXT("Reflection"), TEXT("倒影分档")},
        {TEXT("BaseColorBoundary"), TEXT("基础色交界")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonOutlineSource"), OutlineSources, bChinese);
    const FEnumText ReflectionStyles[] = {
        {TEXT("Native"), TEXT("原生")},
        {TEXT("HardBands"), TEXT("简化硬边分档（保留色相）")},
        {TEXT("TwoTone"), TEXT("亮暗二分（亮部原色）")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonReflectionStyle"), ReflectionStyles, bChinese);
    const FEnumText ScreenSpaceAOModes[] = {
        {TEXT("Disabled"), TEXT("关闭")},
        {TEXT("DirectCut"), TEXT("直接二分")},
        {TEXT("SoftBand"), TEXT("柔和分档")},
        {TEXT("StableBinary"), TEXT("稳定硬边")},
        {TEXT("DualScale"), TEXT("双尺度硬边")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonScreenSpaceAOMode"), ScreenSpaceAOModes, bChinese);
    const FEnumText MaterialOcclusionModes[] = {
        {TEXT("Disabled"), TEXT("关闭")},
        {TEXT("Grayscale"), TEXT("材质灰度")},
        {TEXT("HardTwoTone"), TEXT("硬边二分")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonMaterialOcclusionMode"), MaterialOcclusionModes, bChinese);
    const FEnumText OcclusionModes[] = {
        {TEXT("Native"), TEXT("原生")},
        {TEXT("Unified"), TEXT("统一强度")},
        {TEXT("Legacy"), TEXT("旧版设置")},
        {TEXT("HardTwoTone"), TEXT("硬边二分")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonIndirectOcclusionMode"), OcclusionModes, bChinese);
    // [DeferredToon] Enum labels use the same editor-only language toggle.
    const FEnumText SpecularStyles[] = {
        {TEXT("Native"), TEXT("原生")},
        {TEXT("HardSingleBand"), TEXT("硬边单档")},
        {TEXT("HardMultiBand"), TEXT("硬边多档")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonDirectSpecularStyle"), SpecularStyles, bChinese);
    const FEnumText SpecularColorModes[] = {
        {TEXT("NativeChroma"), TEXT("材质与灯光颜色")},
        {TEXT("FixedColor"), TEXT("固定颜色替换")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonDirectSpecularColorMode"), SpecularColorModes, bChinese);
    // Use the same public numbering as the renderer CVar; saved enum values never change.
    for (const DeferredToonDebugViews::FEntry& Entry : DeferredToonDebugViews::Entries)
    {
        if (Entry.bHidden) { continue; }
        const FString Label = FString::Printf(TEXT("%d - %s"), Entry.PublicIndex, Entry.Chinese);
        const FEnumText Texts[] = {{Entry.Name, *Label}};
        TranslateEnum(TEXT("/Script/Engine.EDeferredToonDebugView"), Texts, bChinese);
    }
    const FEnumText FollowGlobal[] = {{TEXT("ConsoleGlobal"), TEXT("跟随全局 / 控制台")}};
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonDebugView"), FollowGlobal, bChinese);
    const FEnumText Enum2[] = {
        {TEXT("StyleProfile"), TEXT("风格数据资产")},
        {TEXT("InlineLayers"), TEXT("盒体内配置")},
        {TEXT("DefaultStack"), TEXT("不使用分层")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonStyleSource"), Enum2, bChinese);
    const FEnumText Enum3[] = {
        {TEXT("Unknown"), TEXT("无")},
        {TEXT("DirectLight"), TEXT("直接光")},
        {TEXT("NativeShadow"), TEXT("原生阴影")},
        {TEXT("ShadowChannel"), TEXT("艺术阴影通道")},
        {TEXT("AmbientOcclusion"), TEXT("屏幕空间 AO")},
        {TEXT("BaseColor"), TEXT("材质底色")},
        {TEXT("WorldNormal"), TEXT("世界空间法线")},
        {TEXT("Roughness"), TEXT("粗糙度")},
        {TEXT("ShadingModel"), TEXT("着色模型")},
        {TEXT("Depth"), TEXT("深度")},
        {TEXT("Velocity"), TEXT("运动速度")},
        {TEXT("SpecularDirectLight"), TEXT("直接光高光")},
        {TEXT("DirectLightFacing"), TEXT("朝向受光（N·L）")},
        {TEXT("EffectiveDirectLight"), TEXT("有效直接漫反射")},
        {TEXT("EffectiveLightResponse"), TEXT("有效受光响应")},
        {TEXT("IndirectDiffuse"), TEXT("间接漫反射")},
        {TEXT("SkyDiffuseBeforeAO"), TEXT("天光漫反射（AO 前）")}, // [DeferredToon]
        {TEXT("SkyOcclusion"), TEXT("天光综合遮蔽")},
        {TEXT("IndirectOcclusion"), TEXT("间接漫反射综合遮蔽（天光）")},
        {TEXT("IndirectDiffuseBeforeOcclusion"), TEXT("遮蔽前间接漫反射（天光）")},
        {TEXT("DeprecatedShadowBuffer"), TEXT("旧版阴影缓冲（已弃用）")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonStyleInputId"), Enum3, bChinese);
    const FEnumText Enum4[] = {
        {TEXT("RGB"), TEXT("RGB")},
        {TEXT("R"), TEXT("红（R）")},
        {TEXT("G"), TEXT("绿（G）")},
        {TEXT("B"), TEXT("蓝（B）")},
        {TEXT("A"), TEXT("A 通道")},
        {TEXT("Luminance"), TEXT("亮度")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonStyleInputChannel"), Enum4, bChinese);
    const FEnumText Enum5[] = {
        {TEXT("Multiply"), TEXT("相乘")},
        {TEXT("Add"), TEXT("相加")},
        {TEXT("Replace"), TEXT("替换")},
    };
    TranslateEnum(TEXT("/Script/Engine.EDeferredToonStyleLayerOperation"), Enum5, bChinese);
}
}
