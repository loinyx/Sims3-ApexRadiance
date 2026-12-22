#pragma once
// Menu icons: Phosphor, fill weight (MIT License, third_party/phosphor/LICENSE), drawn as glyphs of a small font.
//  - third_party/phosphor/icons/*.svg are the drawings; tools/phosphor_icons.py turns them into the font in
//    ui/phosphor_data.h, one glyph per IconId in the order below. Run it after changing the list.
//  - ImGui rasterizes a glyph the first time a size is drawn. An icon's glyph box is the square asked for, on whole
//    pixels, so icons are as sharp as the text at every scale.
//  - The close cross and the drag handle are the bold weight: their fill drawings are a plate with the sign cut out,
//    a box inside the button's own box.
// Render thread only (the menu is drawn there, under the overlay's ImGui lock).
#include "imgui.h"
#include <string_view>

namespace ApexUi {

// Each line: the name presets save (it never changes), then the drawing in third_party/phosphor/icons
enum class IconId : int {
    Activity,          // activity, pulse-fill
    Aperture,          // aperture, aperture-fill
    AppWindow,         // app-window, app-window-fill
    Armchair,          // armchair, armchair-fill
    Blend,             // blend, gradient-fill
    Bug,               // bug, bug-fill
    Camera,            // camera, camera-fill
    ChevronDown,       // chevron-down, caret-down-fill
    ChevronRight,      // chevron-right, caret-right-fill
    CircleCheck,       // circle-check, check-circle-fill
    CircleDashed,      // circle-dashed, circle-dashed-fill
    Columns2,          // columns-2, square-split-horizontal-fill
    Contrast,          // contrast, circle-half-fill
    Crosshair,         // crosshair, crosshair-fill
    Download,          // download, download-simple-fill
    Droplet,           // droplet, drop-fill
    ExternalLink,      // external-link, arrow-square-out-fill
    Fence,             // fence, barn-fill
    Heart,             // heart, heart-fill
    House,             // house, house-fill
    Image,             // image, image-fill
    Info,              // info, info-fill
    Keyboard,          // keyboard, keyboard-fill
    LandPlot,          // land-plot, map-pin-area-fill
    Layers,            // layers, stack-fill
    Lightbulb,         // lightbulb, lightbulb-fill
    ListChecks,        // list-checks, list-checks-fill
    Maximize,          // maximize, corners-out-fill
    MirrorRound,       // mirror-round, flip-horizontal-fill
    Monitor,           // monitor, monitor-fill
    MoonStar,          // moon-star, moon-stars-fill
    Moon,              // moon, moon-fill
    Palette,           // palette, palette-fill
    Puzzle,            // puzzle, puzzle-piece-fill
    RotateCcw,         // rotate-ccw, arrow-counter-clockwise-fill
    Save,              // save, floppy-disk-fill
    Scan,              // scan, scan-fill
    Settings,          // settings, gear-six-fill
    SlidersHorizontal, // sliders-horizontal, sliders-horizontal-fill
    Snowflake,         // snowflake, snowflake-fill
    Sparkles,          // sparkles, sparkle-fill
    Spline,            // spline, polygon-fill
    SunMedium,         // sun-medium, sun-dim-fill
    Sun,               // sun, sun-fill
    Thermometer,       // thermometer, thermometer-fill
    Trees,             // trees, park-fill
    TriangleAlert,     // triangle-alert, warning-fill
    Type,              // type, text-aa-fill
    WavesHorizontal,   // waves-horizontal, waves-fill
    Wrench,            // wrench, wrench-fill
    X,                 // x, x-bold
    Search,            // search, magnifying-glass-fill
    Undo2,             // undo-2, arrow-u-up-left-fill
    Check,             // check, check-fat-fill
    Gauge,             // gauge, gauge-fill
    Eye,               // eye, eye-fill
    Bookmark,          // bookmark, bookmark-simple-fill
    Trash2,            // trash-2, trash-fill
    UserRound,         // user-round, user-fill
    Star,              // star, star-fill
    Coffee,            // coffee, coffee-fill
    Flower2,           // flower-2, flower-fill
    Leaf,              // leaf, leaf-fill
    Flame,             // flame, fire-fill
    Cloud,             // cloud, cloud-fill
    CloudMoon,         // cloud-moon, cloud-moon-fill
    Rainbow,           // rainbow, rainbow-fill
    Mountain,          // mountain, mountains-fill
    Gem,               // gem, sketch-logo-fill
    Diamond,           // diamond, diamond-fill
    Music,             // music, music-notes-fill
    Gamepad2,          // gamepad-2, game-controller-fill
    Cat,               // cat, cat-fill
    Dog,               // dog, dog-fill
    Skull,             // skull, skull-fill
    Rocket,            // rocket, rocket-launch-fill
    Bed,               // bed, bed-fill
    Bath,              // bath, bathtub-fill
    Sofa,              // sofa, couch-fill
    Lamp,              // lamp, lamp-fill
    LampDesk,          // lamp-desk, headlights-fill
    LampFloor,         // lamp-floor, lighthouse-fill
    LampCeiling,       // lamp-ceiling, lamp-pendant-fill
    Baby,              // baby, baby-fill
    Users,             // users, users-fill
    Shirt,             // shirt, t-shirt-fill
    ChefHat,           // chef-hat, chef-hat-fill
    Utensils,          // utensils, fork-knife-fill
    Cake,              // cake, cake-fill
    Wine,              // wine, wine-fill
    Guitar,            // guitar, guitar-fill
    BookOpen,          // book-open, book-open-fill
    Briefcase,         // briefcase, briefcase-fill
    GraduationCap,     // graduation-cap, graduation-cap-fill
    Car,               // car, car-fill
    TreePalm,          // tree-palm, tree-palm-fill
    Tent,              // tent, tent-fill
    Sprout,            // sprout, plant-fill
    Fish,              // fish, fish-fill
    PawPrint,          // paw-print, paw-print-fill
    Gift,              // gift, gift-fill
    PartyPopper,       // party-popper, confetti-fill
    Crown,             // crown, crown-fill
    Sunset,            // sunset, sun-horizon-fill
    CloudRain,         // cloud-rain, cloud-rain-fill
    WandSparkles,      // wand-sparkles, magic-wand-fill
    PanelLeftOpen,     // panel-left-open, sidebar-simple-fill
    Ellipsis,          // ellipsis, dots-three-outline-fill
    ChevronUp,         // chevron-up, caret-up-fill
    FlaskConical,      // flask-conical, flask-fill
    FolderOpen,        // folder-open, folder-open-fill
    Power,             // power, power-fill
    Video,             // video, video-camera-fill
    SwatchBook,        // swatch-book, swatches-fill
    Settings2,         // settings-2, faders-horizontal-fill
    Plus,              // plus, plus-circle-fill
    Package,           // package, package-fill
    Library,           // library, books-fill
    GripVertical,      // grip-vertical, dots-six-vertical-bold
    Pencil,            // pencil, pencil-simple-fill
    Minus,             // minus, minus-circle-fill
    RefreshCw,         // refresh-cw, arrows-clockwise-fill
    Send,              // send, paper-plane-tilt-fill
    SunDim,            // sun-dim, subtract-fill
    PersonStanding,    // person-standing, person-fill
    CloudSun,          // cloud-sun, cloud-sun-fill
    ArrowRight,        // arrow-right, arrow-right-fill
    SunMoon,           // sun-moon, circle-half-tilt-fill
    Pipette,           // pipette, eyedropper-fill
    Waves,             // waves, swimming-pool-fill
    ListFilter,        // list-filter, funnel-fill
    Clock,             // clock, clock-fill
    Copy,              // copy, copy-fill
    ArrowLeft,         // arrow-left, arrow-left-fill
    CloudFog,          // cloud-fog, cloud-fog-fill
    Hourglass,         // hourglass, hourglass-medium-fill
    Globe,             // globe, globe-hemisphere-west-fill
    CircleHelp,        // circle-question-mark, question-fill
    Share2,            // share-2, share-network-fill
    FileText,          // file-text, file-text-fill
    FileCode,          // file-code, file-code-fill
    Droplets,          // droplets, drop-half-bottom-fill
    Triangle,          // triangle, triangle-fill
    CircleDot,         // circle-dot, radio-button-fill
    Sparkle,           // sparkle, star-four-fill
    Circle,            // circle, circle-fill
    Timer,             // timer, timer-fill
    Wind,              // wind, wind-fill
    Ruler,             // ruler, ruler-fill
    Focus,             // focus, user-focus-fill
    FileImage,         // file-image, file-image-fill
    HardDrive,         // hard-drive, hard-drive-fill
    Cpu,               // cpu, cpu-fill
    Zap,               // zap, lightning-fill
    Volume2,           // volume-2, speaker-high-fill
    Languages,         // languages, translate-fill
    DoorOpen,          // door-open, door-open-fill
    BrickWall,         // brick-wall, wall-fill
    LampWallUp,        // lamp-wall-up, flashlight-fill
    Footprints,        // footprints, footprints-fill
    EyeOff,            // eye-off, eye-slash-fill
    MousePointer2,     // mouse-pointer-2, cursor-fill
    CirclePlay,        // circle-play, play-circle-fill
    Map,               // map, map-trifold-fill
    MoveHorizontal,    // move-horizontal, arrows-horizontal-fill
    MoveVertical,      // move-vertical, arrows-vertical-fill
    Archive,           // archive, archive-fill
    FileSearch,        // file-search, file-magnifying-glass-fill
    MemoryStick,       // memory-stick, memory-fill
    Code,              // code, code-fill
    Box,               // box, cube-fill
    ImageDown,         // image-down, tray-arrow-down-fill
    FileClock,         // file-clock, clock-counter-clockwise-fill
    Bell,              // bell, bell-fill
    Component,         // component, diamonds-four-fill
    ScanSearch,        // scan-search, binoculars-fill
    Building2,         // building-2, buildings-fill
    Proportions,       // proportions, four-k-fill
    Folder,            // folder, folder-fill
    Film,              // film, film-strip-fill
    Clapperboard,      // clapperboard, film-slate-fill
    BookImage,         // book-image, images-fill
    PaintRoller,       // paint-roller, paint-roller-fill
    Projector,         // projector, projector-screen-fill
    SlidersVertical,   // sliders-vertical, faders-fill
    Grip,              // grip, checkerboard-fill
    Tv,                // tv, television-fill
    ChartSpline,       // chart-spline, chart-line-fill
    Frame,             // frame, selection-all-fill
    Rows3,             // rows-3, rows-fill
    Columns3,          // columns-3, columns-fill
    Shield,            // shield, shield-fill
    Scale,             // scale, scales-fill
    Vignette,          // vignette, vignette-fill
    Scissors,          // scissors, scissors-fill
    Grid3x3,           // grid-3x3, grid-nine-fill
    TreeDeciduous,     // tree-deciduous, tree-fill
    Headphones,        // headphones, headphones-fill
    Move,              // move, arrows-out-cardinal-fill
    Count,
    None = Count, // "no icon" for widgets that take an optional one
};

// Adds the icon font to an atlas (VioletTheme::LoadFonts; VioletTheme::IconFont() is what DrawIcon uses)
ImFont* AddIconFont(ImFontAtlas* atlas);

const char* IconName(IconId id);
IconId IconFromName(const std::string_view name);

// Draws the icon in dl with its top-left corner at pos, sizePx wide and high, in color. Nothing for IconId::None.
void DrawIcon(ImDrawList* dl, IconId id, ImVec2 pos, float sizePx, ImU32 color);
// Same, into the current window's draw list (no item is submitted).
void Icon(IconId id, ImVec2 pos, float sizePx, ImU32 color);
// Inline: submits a sizePx square item at the cursor (Dummy) and draws the icon in it, vertically centred on the text
// line when the icon is smaller than it. Follow with ImGui::SameLine() to put a label after it.
void InlineIcon(IconId id, float sizePx, ImU32 color);
// An icon (text-sized) then the label, on one line (the label is a normal text item, hover it for a tooltip).
void IconLabel(IconId id, const char* label, ImU32 iconColor);

} // namespace ApexUi
