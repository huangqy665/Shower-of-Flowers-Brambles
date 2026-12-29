#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gui_list_model.hpp"

namespace dillen::presentation { class GuiAssetCatalog; }

namespace dillen::presentation::gui
{

enum class ValueKind
{
	Scalar,
	Block
};

struct GuiObject;

struct GuiValue
{
	ValueKind kind = ValueKind::Scalar;
	std::string scalar;
	std::shared_ptr<GuiObject> block;
};

struct GuiField
{
	std::string name;
	GuiValue value;
	int line = 0;
};

struct GuiObject
{
	std::vector<GuiField> fields;
};

struct GuiDocument
{
	std::filesystem::path path;
	GuiObject root;
};

struct GuiNineSliceInsets
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool Enabled() const
    {
        return left > 0
            || top > 0
            || right > 0
            || bottom > 0;
    }
};

struct SpriteResource
{
	std::string name;
	std::filesystem::path textureFile;
	std::string effectFile;
	std::string loadType;
	std::string frameLayout = "horizontal";
	std::string animationMode = "loop";
	int frameCount = 1;
	int animationStartFrame = 1;
	int animationEndFrame = 0;
	int animationFrameTimeMilliseconds = 0;
	int animationOffsetMilliseconds = 0;
	bool autoAnimate = false;
	bool noRefCount = false;
	// From tileSpriteType / corneredTileSpriteType: the page is a TILE to be
	// repeated, and `size` is the tile rather than the drawn area.
	bool tiled = false;
	int tileWidth = 0;
	int tileHeight = 0;
	// From corneredTileSpriteType: the sprite's own nine-slice corners, so a
	// dialog frame keeps its borders without every widget authoring insets.
	GuiNineSliceInsets cornerInsets;
	// From maskedShieldType: a second page that masks the first. Nothing here
	// applies it -- one sampler, one texture -- so a sprite that has one is
	// recorded and left undrawn rather than drawn unmasked, which would put a
	// square flag where a shield belongs.
	std::string maskFile;
};

enum class GuiChartKind { Pie, Line };

struct GuiChartResource
{
    std::string name;
    GuiChartKind kind = GuiChartKind::Pie;
    int width = 0, height = 0;
    int lineWidth = 1;
    bool outline = false;
    bool transparent = true;
};

struct ProgressBarResource
{
	std::string name;
	std::string textureFile1;
	std::string textureFile2;
	std::string effectFile;
	float color[3] = {1.0f, 1.0f, 1.0f};
	float secondColor[3] = {1.0f, 1.0f, 1.0f};
	int width = 0;
	int height = 0;
	bool horizontal = true;
	bool HasTexturePair() const { return width > 0 && height > 0 && !textureFile1.empty() && !textureFile2.empty(); }
};

struct PositionResource
{
	std::string name;
	int x = 0;
	int y = 0;
};

struct GuiRgbaColor
{
	float r = 1.0f;
	float g = 1.0f;
	float b = 1.0f;
	float a = 1.0f;
};

struct GuiEffectResource
{
	std::string name;
	std::string effect = "tint";
	GuiRgbaColor color;
	float minimum = 0.5f;
	float maximum = 1.0f;
	float speed = 1.0f;
	float phaseDegrees = 0.0f;
	bool enabled = true;
};

// A `bitmapfont` declaration: the table that maps the name a widget writes to
// the face that is actually baked.
//
// A widget says `font = "Arial12_black"`, and no such file exists. The corpus
// declares it as the face `Arial14chi` drawn in black, plus a table of escape
// codes that recolour runs mid-string. So the name in a .gui is a STYLE, not a
// file, and resolving it needs this table -- which is why parsing it belongs
// here beside the sprite and position tables rather than in whoever loads
// fonts.
//
// The D3D9 host never needed this: it rasterised every string with GDI+ and a
// system font, so a baked face and its colour table were both irrelevant to
// it. That is why this arrived unparsed with the rest of the interpreter.
struct BitmapFontResource
{
	// The name a widget writes.
	std::string name;
	// The baked face it resolves to -- a `.fnt` descriptor's stem.
	std::string fontName;
	// Default colour for the whole string. Authored as 0xAARRGGBB.
	GuiRgbaColor color{1.0f, 1.0f, 1.0f, 1.0f};
	// Single-character escape codes that recolour the rest of a run. Kept as
	// declared; applying them is the text layer's business, not the table's.
	std::unordered_map<char, GuiRgbaColor> colorOverrides;
	bool effect = true;
};

// A `font` declaration: the OTHER font table.
//
// The corpus carries two, and a widget's `font =` may name either. The most
// used styles are bitmap (Arial12 -> the baked face Arial14chi); the second
// most used is not (Arial12_headline is a system family at a pixel height).
// Parsing only one table leaves a hundred and ten captions with no resolvable
// font, which is why both are here.
struct OutlineFontResource
{
	// The name a widget writes.
	std::string name;
	// A system font family, not a baked face.
	std::string fontName;
	int height = 0;
	std::string charset;
	GuiRgbaColor color{1.0f, 1.0f, 1.0f, 1.0f};
};

struct IndexedMapColorStop
{
	float minimum = 0.0f;
	GuiRgbaColor color;
};

struct IndexedMapSourceItem
{
	uint16_t id = 0;
	std::string name;
};

struct IndexedMapResource
{
	std::string name;
	std::filesystem::path textureFile;
	std::filesystem::path indexFile;
	std::filesystem::path sourceDefinitionFile;
	std::filesystem::path sourceProvinceFile;
	std::filesystem::path sourceGroupFile;
	std::vector<IndexedMapSourceItem> sourceItems;
	GuiRgbaColor sourceFillColor;
	GuiRgbaColor sourceBoundaryColor;
	GuiRgbaColor boundaryColor;
	GuiRgbaColor hoverColor{1.0f, 1.0f, 1.0f, 0.0f};
	std::vector<IndexedMapColorStop> colorStops;
	int cropPadding = 0;
	int boundaryWidth = 0;
	bool flipVertical = false;
	bool drawBoundaries = false;
};

enum class WidgetType
{
	Window,
	Image,
	Text,
	Button,
	ListBox,
	ProgressBar,
	ScrollBar,
	ColorBox,
	IndexedMap,
	MarkerLayer,
	// A toggle drawn as a sprite. Seventy-seven of these in the corpus, and
	// until now every one of them -- and everything nested inside it -- was
	// dropped, because an unrecognised child tag takes its whole subtree with
	// it.
	Checkbox,
	// A text input with its own background FILE rather than a declared
	// sprite. The text is placed like any other; the background is a second
	// resolution path this layer does not have.
	EditBox,
	// A container whose children overlap by a declared spacing. It draws
	// nothing itself -- like ListBox -- but recognising it is what lets its
	// children exist at all.
	OverlappingBox,
	Custom,
	Unknown
};

struct GuiRect
{
	int x = 0;
	int y = 0;
	int width = 0;
    int height = 0;
};

struct GuiTransform2D
{
	float rotationDegrees = 0.0f;
	float scaleX = 1.0f;
	float scaleY = 1.0f;
	float pivotX = 0.5f;
	float pivotY = 0.5f;
	bool flipX = false;
	bool flipY = false;
};

struct GuiActionBinding
{
    std::string onClick;
    std::string onPress;
    std::string onRelease;
    std::string onHoverEnter;
    std::string onHoverLeave;
    std::string onDragStart;
    std::string onDrag;
    std::string onDragEnd;
    std::string onRightClick;
};

enum class GuiSpriteSizing
{
    Declared,
    Selected
};

enum class GuiTextPlacement
{
	Control,
	Instant,
	FittedBox,
	CenteredBox,
	ContentBox
};

struct GuiListBoxFrame
{
	int inset = 0;
	int scrollbarOffsetX = 0;
	int scrollbarOffsetY = 0;
	bool fitRows = false;
	std::optional<int> emptyTop;
};

struct WidgetDefinition
{
	WidgetType type = WidgetType::Unknown;
	std::string name;
	std::string parent;
	std::string spriteName;
	std::string spriteSource;
	std::string spriteValuePrefix;
	GuiSpriteSizing spriteSizing = GuiSpriteSizing::Declared;
	std::string frameSource;
	std::string rotationSource;
	std::string transformScaleSource;
	std::string transformScaleXSource;
	std::string transformScaleYSource;
	std::string animationMode;
	std::string animationTimeSource;
	std::string frameSpriteName;
	std::string backgroundWidgetName;
	std::string pressedSpriteName;
	std::string pressedSpriteSource;
	std::string text;
	std::string textSource;
	std::string localizationKey;
	std::string font;
	std::string customType;
	std::string templateName;
	std::string rowStepPosition;
	std::string rowStartPosition;
	std::string rowEndPosition;
	std::optional<GuiListBoxFrame> listBoxFrame;
	std::string scrollBarName;
	std::string disabledByListName;
	std::string disabledMatchField;
	std::string disabledFilterField;
	std::string disabledFilterValueSource;
	std::string itemFilterField;
	std::string itemFilterValueSource;
    std::string sliderName;
	std::string trackName;
	std::string leftButtonName;
	std::string rightButtonName;
	bool horizontalScroll = false;
	bool nativeIconRotation = false;
	std::string progressResourceName;
	std::string indexedMapResourceName;
	std::string effectResourceName;
	std::string effectSource;
	std::string effectTimeSource;
	std::string dataSource;
	std::string catalogSource;
	std::string mapWidgetName;
	std::string portraitSource;
	std::string tintSource;
	std::string regionSource;
	std::string markerXSource;
	std::string markerYSource;
	std::string descriptionSource;
	std::string nameSource;
	int progressColorIndex = 0;
	int frame = 1;
	int animationStartFrame = 0;
	int animationEndFrame = 0;
	int animationFrameTimeMilliseconds = 0;
	int animationOffsetMilliseconds = 0;
	std::string orientation;
	std::string layoutMode;
    std::string positionType;
    std::string scaleMode;
	GuiTextPlacement textPlacement = GuiTextPlacement::Control;
	bool truncateText = false;
	int textBorderX = 0;
	int textBorderY = 0;
	// A numeric `scale`: the sprite is drawn at this multiple of its own
	// size. Zero means unset -- not "scale to nothing" -- because the
	// field is absent far more often than it is present.
	float scaleFactor = 0.0f;
    GuiNineSliceInsets nineSlice;
	GuiNineSliceInsets tooltipNineSlice;
    std::string alignment;
    std::string writingMode;
    std::string renderMode;
    std::string valueSource;
    std::string tooltip;
	std::string tooltipSource;
	std::string tooltipLocalizationKey;
	std::string tooltipSpriteName;
	std::string tooltipFont;
	std::string tooltipScaleMode;
	std::string tooltipPlacement;
	std::string markerActionSpriteName;
	std::string markerActionName;
	std::string markerActionLocalizationKey;
	std::string markerStackSource;
	std::string markerStackOrderSource;
	std::string markerStackDirection;
	std::string dragAxis;
	std::string dragTrackName;
	std::string dragValueSource;
    std::string visibleWhen;
    std::string enabledWhen;
    std::string xOffsetSource;
    std::string yOffsetSource;
    std::string revealItemSource;
    std::string revealRequestSource;
    GuiActionBinding actions;
    GuiRect rect;
	GuiRect markerRect;
	GuiRect portraitRect;
	GuiRect tooltipRect;
	GuiRect markerActionRect;
	GuiRgbaColor lineColor;
	GuiRgbaColor tooltipColor;
	GuiTransform2D transform;
    int spacing = 0;
    int columnSpacing = 0;
	int polarCenterX = -1;
	int polarCenterY = -1;
	int polarRingCount = 0;
	int polarInnerRadius = 0;
	int polarOuterRadius = 0;
	int polarRingSpacing = 0;
	std::vector<int> polarRingItemCounts;
    int zOrder = 0;
    int frameZOrder = 0;
    int fontSize = 0;
	int lineSpacing = 0;
	int lineWidth = 0;
	int tooltipPadding = 0;
	int tooltipSearchStep = 0;
	int tooltipFontSize = 0;
	int tooltipLineSpacing = 0;
	int tooltipDelayMilliseconds = 0;
	int minimumThumbSize = 0;
	int markerActionFontSize = 0;
	int markerStackSpacing = 0;
	int dragSteps = 0;
	float opacity = 1.0f;
		// 控件自身透明度。
	// 0.0 = 完全透明
	// 1.0 = 完全不透明
	//
	// 注意：
	// 这里存储的是 definition 自身的 opacity，
	// 真正渲染时使用的是 GuiResolvedWidget::opacity。
	float value = 0.0f;
	float polarStartAngle = 180.0f;
	float polarEndAngle = 360.0f;
	float dragMinimum = 0.0f;
	float dragMaximum = 1.0f;
	float dragStep = 0.0f;
	float disabledBrightness = 1.0f;
	bool disabledGrayscale = false;
	float disabledOpacity = 1.0f;
	float textColor[3] = {1.0f, 1.0f, 1.0f};
	float tooltipTextColor[3] = {1.0f, 1.0f, 1.0f};
	bool fillFromEnd = false;
	bool drawBackground = true;
	bool animate = false;
	bool animateSpecified = false;
    bool visible = true;
    bool enabled = true;
    bool localized = false;
    bool wrap = false;
    bool draggable = false;
    bool localizeTooltip = false;
	bool tooltipWrap = true;
	bool avoidTooltipOverlap = false;
	bool dragInverted = false;
    bool clipChildren = false;
    bool clipHorizontal = true;
    bool wholeRows = false;
    bool scrollToEnd = false;
    bool moveable = false;
	bool fullScreen = false;
	bool fullScreenSpecified = false;
    int dragHeight = 0;
	std::vector<WidgetDefinition> children;

	bool HasListHitSurface() const
	{
		return rowStepPosition.empty() && rowStartPosition.empty() && layoutMode != "overlap"
			&& (!listBoxFrame || (drawBackground && !spriteName.empty()));
	}
};

int ResolveSpriteFrameIndex(
	const SpriteResource& resource,
	const WidgetDefinition& widget,
	uint64_t animationTimeMilliseconds,
	int sourcedFrame = 0,
	bool hasSourcedFrame = false
);

GuiRect ResolveSpriteFrameSourceRect(
	const SpriteResource& resource,
	int textureWidth,
	int textureHeight,
	int frame
);

struct StaticDataValueDefinition
{
	std::string name;
	GuiDataValue value;
};

struct StaticDataListDefinition
{
	std::string name;
	GuiListModel model;
};

struct WindowDefinition : WidgetDefinition
{
	std::string layoutVariant;
	bool defaultLayout = false;
	std::vector<StaticDataValueDefinition> staticValues;
	std::vector<StaticDataListDefinition> staticLists;
};

struct GuiTextCommand;

struct GuiTextExtent
{
    int height = 0;
    int lineAdvance = 0;
};

class GuiConditions;

struct GuiLayoutContext
{
    std::function<bool(std::string_view)> conditionEvaluator;
    std::function<std::string(std::string_view)> textResolver;
    std::function<const GuiListModel*(std::string_view)> listResolver;
    std::function<double(std::string_view)> valueResolver;
    std::function<std::string(std::string_view)> localizationResolver;
	std::function<bool(std::string_view, int&, int&)> textureSize;
	GuiRect rootClientRect;
	bool hasRootClientRect = false;
    int windowOffsetX = 0;
    int windowOffsetY = 0;
    bool orientationUsesParentOrigin = false;
    bool localizeStaticText = false;
    std::function<GuiTextExtent(const GuiTextCommand&)> measureText;
    std::function<std::string(std::string_view)> dataPathResolver;
    std::shared_ptr<const GuiConditions> conditions;

    std::string ResolveCaption(const WidgetDefinition& definition, uint64_t itemId = 0,
        std::optional<std::string> rowValue = {}) const;
};

struct GuiResolvedWidget
{
    const WidgetDefinition* definition = nullptr;
    GuiRect rect;
    bool visible = true;
    bool enabled = true;
	// 最终有效透明度。
	//
	// root:
	//     definition.opacity
	//
	// child:
	//     parent.opacity * definition.opacity
	float opacity = 1.0f;
    int depth = 0;
	int zOrder = 0;
	std::size_t order = 0;
	GuiRect clipRect;
	bool hasClipRect = false;
	GuiTransform2D transform;
	std::string listName;
	int listIndex = -1;
	uint64_t listItemId = 0;
    std::string spriteName;
    int sourcedFrame = 0;
    std::optional<double> progressValue;
    std::shared_ptr<const GuiListModel> chartData;
    const WidgetDefinition* listSlot = nullptr;
    std::optional<std::string> initialEditText;
    std::uint32_t imageTint = 0xffffffffu;
    const WidgetDefinition* scrollbarOwner = nullptr;
};

struct GuiListDefinitionParts
{
    const WidgetDefinition* slot = nullptr;
    const WidgetDefinition* localTemplate = nullptr;
    const WidgetDefinition* scrollbar = nullptr;
    std::size_t windowOrder = 0;
};

GuiListDefinitionParts ResolveGuiListDefinition(const WidgetDefinition& owner,
    std::string_view listName, const WidgetDefinition* listSlot = nullptr);

struct GuiListItemLayout
{
    const WidgetDefinition* definition = nullptr;
    std::size_t index = 0;
    GuiRect rect;
    bool visible = true;
    bool enabled = true;
    int zOrder = 0;
};

struct GuiListBinding
{
    bool valid = false;
    std::string listName;
    std::string templateName;
    std::string scrollbarName;
    std::string sliderName;
    std::string trackName;
	std::string disabledByListName;
	std::string disabledMatchField;
	std::string disabledFilterField;
    std::string disabledFilterValueSource;
	std::string itemFilterField;
	std::string itemFilterValueSource;
	std::string layoutMode;
    GuiRect viewport;
	GuiRect clipRect;
    GuiRect scrollbar;
    GuiRect item;
    int spacing = 0;
    int columnSpacing = 0;
	int leadingSpacing = 0;
	int columns = 1;
	int rowStep = 1;
	int minimumThumbSize = 0;
	bool wholeRows = false;
	bool wrapRows = false;
};

enum class GuiTextAlignment
{
    Left,
    Center,
    Right
};

struct GuiTextCommand
{
    const WidgetDefinition* definition = nullptr;
    GuiRect rect;
    std::string text;
    std::string font;
    GuiTextAlignment alignment = GuiTextAlignment::Left;
    int fontSize = 0;
    float color[3] = {1.0f, 1.0f, 1.0f};
    int zOrder = 0;
    int lineSpacing = 0;
    bool wrap = false;
    GuiRect clipRect;
    bool hasClipRect = false;
    std::string listName;
    int listIndex = -1;
    std::uint64_t listItemId = 0;
    float opacity = 1.0f;
};

class GuiInterpreter
{
public:
	void SetStrictLegacyFiles(bool enabled)
	{
		strictLegacyFiles_ = enabled;
	}

	bool StrictLegacyFiles() const
	{
		return strictLegacyFiles_;
	}

	bool LoadDirectory(
		const std::filesystem::path& root,
		std::string& error
	);

	// Loads an explicitly ordered source set. Callers that compose Packages
	// decide precedence before reaching the interpreter; later files override
	// earlier resource declarations in that declared order.
	bool LoadFiles(
		const std::vector<std::filesystem::path>& paths,
		std::string& error
	);

	bool LoadFile(
		const std::filesystem::path& path,
		std::string& error
	);

	// Parses bytes already acquired and integrity-checked by a Package loader.
	// Keeping filesystem ownership outside this entry point lets Dillen feed
	// the interpreter from its Presentation Asset pipeline instead of asking
	// the interpreter to discover authoritative sources on disk.
	bool LoadSource(
		const std::filesystem::path& path,
		std::string_view source,
		std::string& error
	);

	const SpriteResource* FindSprite(
		const std::string& name
	) const;

    const GuiChartResource* FindChart(const std::string& name) const;
	const ProgressBarResource* FindProgressBar(
		const std::string& name
	) const;

	const IndexedMapResource* FindIndexedMap(
		const std::string& name
	) const;

	const PositionResource* FindPosition(
		const std::string& name
	) const;

	std::filesystem::path ResolveTexture(
		const std::string& resourceName,
		const std::filesystem::path& projectRoot
	) const;

	std::filesystem::path ResolveAssetPath(
		const std::filesystem::path& asset,
		const std::filesystem::path& projectRoot
	) const;

	std::filesystem::path ResolveIndexedMapTexture(
		const std::string& resourceName,
		const std::filesystem::path& projectRoot
	) const;

	std::filesystem::path ResolveIndexedMapIndex(
		const std::string& resourceName,
		const std::filesystem::path& projectRoot
	) const;

	const std::vector<GuiDocument>& Documents() const
	{
		return documents_;
	}

	const std::vector<std::string>& LoadDiagnostics() const
	{
		return loadDiagnostics_;
	}

	const std::unordered_map<std::string, SpriteResource>& Sprites() const
	{
		return sprites_;
	}

	const std::unordered_map<std::string, ProgressBarResource>& ProgressBars() const
	{
		return progressBars_;
	}

	const std::unordered_map<std::string, IndexedMapResource>& IndexedMaps() const
	{
		return indexedMaps_;
	}

	const std::unordered_map<std::string, GuiEffectResource>& Effects() const
	{
		return effects_;
	}

	const std::unordered_map<std::string, BitmapFontResource>&
		BitmapFonts() const
	{
		return bitmapFonts_;
	}

	// Null when the name is not declared. A widget may name a font the corpus
	// never declared -- the text layer then has nothing to draw with, and
	// saying so is better than substituting a default that would look like
	// the art was always that way.
	const BitmapFontResource* FindBitmapFont(
		const std::string& name
	) const;

	const std::unordered_map<std::string, OutlineFontResource>&
		OutlineFonts() const
	{
		return outlineFonts_;
	}

	const OutlineFontResource* FindOutlineFont(
		const std::string& name
	) const;

	const std::unordered_map<std::string, PositionResource>& Positions() const
	{
		return positions_;
	}

	const std::vector<WindowDefinition>& Windows() const
	{
		return layouts_->definitions;
	}

	const std::vector<std::size_t>& WindowIndices(const std::string& name) const;
	GuiListDefinitionParts ListDefinition(const WidgetDefinition& owner,
		std::string_view name, const WidgetDefinition* slot) const;

	const WindowDefinition* FindWindow(
		const std::string& name
	) const;
	const WindowDefinition* FindWindow(const std::string& name, const GuiLayoutContext& context) const;
	bool ValidateWindowSprites(const std::string& name, const GuiLayoutContext& context, std::string& error) const;

	const WidgetDefinition* FindTemplate(const std::string& name, const std::string& variant = {}) const;
	const auto& Templates() const noexcept { return templates_; }

	const GuiEffectResource* FindEffect(
		const std::string& name
	) const;

	GuiRect ResolveRootRect(
		const std::string& name,
		const GuiLayoutContext& context = {}
	) const;

	GuiRect ResolveChildRect(
		const GuiRect& parent,
		const WidgetDefinition& child,
        bool orientationUsesParentOrigin = false
	) const;

	std::vector<GuiResolvedWidget> ResolveWindowLayout(
		const std::string& name,
		const GuiLayoutContext& context = {}
	) const;

	std::vector<GuiListItemLayout> InstantiateListItems(
		const std::string& windowName,
		const std::string& listName,
		std::size_t itemCount,
		const GuiLayoutContext& context = {},
		const WidgetDefinition* listSlot = nullptr
	) const;

	std::vector<GuiResolvedWidget> InstantiateListWidgets(
		const std::string& windowName,
		const std::string& listName,
		std::size_t itemCount,
		int scrollOffset = 0,
		const GuiLayoutContext& context = {},
		const WidgetDefinition* listSlot = nullptr
	) const;

	bool ResolveListBinding(
		const std::string& windowName,
		const std::string& listName,
		GuiListBinding& output,
		const GuiLayoutContext& context = {},
		const WidgetDefinition* listSlot = nullptr
	) const;

	std::vector<GuiTextCommand> BuildTextCommands(
		const std::string& windowName,
		const GuiLayoutContext& context = {}
	) const;

	std::vector<GuiTextCommand> BuildListTextCommands(
		const std::string& windowName,
		const std::string& listName,
		const std::vector<std::string>& texts,
		const GuiLayoutContext& context = {},
		const WidgetDefinition* listSlot = nullptr
	) const;

	std::vector<GuiTextCommand> BuildListTextCommands(
		const std::string& windowName,
		const std::string& listName,
		const GuiLayoutContext& context,
		const WidgetDefinition* listSlot = nullptr
	) const;

private:
	friend class dillen::presentation::GuiAssetCatalog;
	bool AppendSource(const std::filesystem::path& path, std::string_view source, std::string& error);
	void PrepareLayouts();
	void RegisterResources(const GuiObject& object);
	void RegisterLayouts(
		const GuiObject& object,
		const std::filesystem::path& path
	);
	bool RegisterBindings(const GuiObject& object, std::string& error);

	std::vector<GuiDocument> documents_;
	std::vector<std::string> loadDiagnostics_;
	std::unordered_map<std::string, SpriteResource> sprites_;
	std::unordered_map<std::string, ProgressBarResource> progressBars_;
    std::unordered_map<std::string, GuiChartResource> charts_;
	std::unordered_map<std::string, IndexedMapResource> indexedMaps_;
	std::unordered_map<std::string, GuiEffectResource> effects_;
	std::unordered_map<std::string, PositionResource> positions_;
	std::unordered_map<std::string, BitmapFontResource> bitmapFonts_;
	std::unordered_map<std::string, OutlineFontResource> outlineFonts_;
	std::unordered_map<std::string, std::vector<std::size_t>> windowIndices_;
	struct PreparedList
	{
		const WidgetDefinition* owner;
		GuiListDefinitionParts parts;
	};
	struct LayoutNode
	{
		const WidgetDefinition* definition;
		std::size_t lexicalParent, parent;
		std::optional<std::size_t> track, prototype;
	};
	struct LayoutIndex
	{
		std::vector<WindowDefinition> definitions;
		std::unordered_map<const WindowDefinition*, std::vector<LayoutNode>> windows;
		std::unordered_map<const WidgetDefinition*, PreparedList> lists;
		std::unordered_map<const WidgetDefinition*, std::unordered_map<std::string, const WidgetDefinition*>> namedLists;
	};
	static std::vector<LayoutNode> PrepareLayout(const WindowDefinition& window, LayoutIndex& index);
	std::shared_ptr<LayoutIndex> layouts_ = std::make_shared<LayoutIndex>();
	std::unordered_map<std::string, WidgetDefinition> templates_;
	bool strictLegacyFiles_ = false;
};

GuiRgbaColor SampleGuiEffect(
	const GuiEffectResource& resource,
	uint64_t elapsedMilliseconds
);

const GuiResolvedWidget* HitTestGuiWidgets(
	const std::vector<GuiResolvedWidget>& widgets,
		int mouseX,
		int mouseY
);

bool PointInsideTransformedWidget(const GuiResolvedWidget& widget, int mouseX, int mouseY);

const GuiResolvedWidget* HitTestGuiHoverWidgets(
	const std::vector<GuiResolvedWidget>& widgets,
	int mouseX,
	int mouseY
);

int HitTestGuiListItems(
	const std::vector<GuiListItemLayout>& items,
	const GuiRect& viewport,
	int scrollOffset,
	int mouseX,
	int mouseY
);

}
