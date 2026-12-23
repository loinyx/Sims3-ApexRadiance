#pragma once
// Menu icons: Microsoft's Fluent UI System Icons, filled style (MIT License, third_party/fluent/LICENSE), drawn as glyphs of
// a small font.
//  - third_party/fluent/icons/*.svg are the drawings; tools/fluent_icons.py turns them into the font in ui/fluent_data.h,
//    one glyph per IconId in the order below. Run it after changing the list.
//  - ImGui rasterizes a glyph the first time a size is drawn. An icon's glyph box is the square asked for, on whole
//    pixels, so icons are as sharp as the text at every scale.
//  - The drawings are the 20-pixel ones; the signs made of lines (cross, check, plus, minus, chevrons, arrow) are the
//    16-pixel ones, whose lines are heavier.
// Render thread only (the menu is drawn there, under the overlay's ImGui lock).
#include "imgui.h"
#include <string_view>

namespace ApexUi {

// Each line: the name presets save (it never changes), then the drawing: third_party/fluent/icons/<drawing>_filled.svg
enum class IconId : int {
    Activity,          // activity, pulse_square_20
    Aperture,          // aperture, scan_20
    AppWindow,         // app-window, window_20
    Armchair,          // armchair, couch_20
    Blend,             // blend, blur_20
    Bug,               // bug, bug_20
    Camera,            // camera, camera_20
    ChevronDown,       // chevron-down, chevron_down_16
    ChevronRight,      // chevron-right, chevron_right_16
    CircleCheck,       // circle-check, checkmark_circle_20
    CircleDashed,      // circle-dashed, circle_hint_20
    Columns2,          // columns-2, layout_column_two_focus_left_20
    Contrast,          // contrast, dark_theme_20
    Crosshair,         // crosshair, my_location_20
    Download,          // download, arrow_download_20
    Import,            // import, document_arrow_down_20
    Droplet,           // droplet, drop_20
    ExternalLink,      // external-link, open_20
    Fence,             // fence, layout_column_four_20
    Heart,             // heart, heart_20
    House,             // house, home_20
    Image,             // image, image_20
    Info,              // info, info_20
    Keyboard,          // keyboard, keyboard_20
    LandPlot,          // land-plot, location_ripple_20
    Layers,            // layers, layer_20
    Lightbulb,         // lightbulb, lightbulb_20
    ListChecks,        // list-checks, task_list_square_ltr_20
    Maximize,          // maximize, full_screen_maximize_20
    MirrorRound,       // mirror-round, flip_horizontal_20
    Monitor,           // monitor, desktop_20
    MoonStar,          // moon-star, weather_moon_20
    Moon,              // moon, weather_moon_20
    Palette,           // palette, color_20
    Puzzle,            // puzzle, puzzle_piece_20
    RotateCcw,         // rotate-ccw, arrow_counterclockwise_20
    Save,              // save, save_20
    Scan,              // scan, scan_object_20
    Settings,          // settings, settings_20
    SlidersHorizontal, // sliders-horizontal, options_20
    Snowflake,         // snowflake, weather_snowflake_20
    Sparkles,          // sparkles, sparkle_20
    Spline,            // spline, bezier_curve_square_20
    SunMedium,         // sun-medium, brightness_high_20
    Sun,               // sun, weather_sunny_20
    Thermometer,       // thermometer, temperature_20
    Trees,             // trees, tree_evergreen_20
    TriangleAlert,     // triangle-alert, warning_20
    Type,              // type, text_font_size_20
    WavesHorizontal,   // waves-horizontal, water_20
    Wrench,            // wrench, wrench_20
    X,                 // x, dismiss_16
    Search,            // search, search_20
    Undo2,             // undo-2, arrow_undo_20
    Check,             // check, checkmark_16
    Gauge,             // gauge, gauge_20
    Eye,               // eye, eye_20
    Bookmark,          // bookmark, bookmark_20
    Trash2,            // trash-2, delete_20
    UserRound,         // user-round, person_20
    Star,              // star, star_20
    Coffee,            // coffee, drink_coffee_20
    Flower2,           // flower-2, clover_20
    Leaf,              // leaf, leaf_one_20
    Flame,             // flame, fire_20
    Cloud,             // cloud, cloud_20
    CloudMoon,         // cloud-moon, weather_partly_cloudy_night_20
    Rainbow,           // rainbow, paint_bucket_20
    Mountain,          // mountain, mountain_trail_20
    Gem,               // gem, premium_20
    Diamond,           // diamond, diamond_20
    Music,             // music, music_note_2_20
    Gamepad2,          // gamepad-2, games_20
    Cat,               // cat, animal_cat_20
    Dog,               // dog, animal_dog_20
    Skull,             // skull, threat_actor_20
    Rocket,            // rocket, rocket_20
    Bed,               // bed, bed_20
    Bath,              // bath, showerhead_20
    Sofa,              // sofa, bench_20
    Lamp,              // lamp, lightbulb_filament_20
    LampDesk,          // lamp-desk, lightbulb_filament_20
    LampFloor,         // lamp-floor, lightbulb_circle_20
    LampCeiling,       // lamp-ceiling, lightbulb_circle_20
    Baby,              // baby, teddy_20
    Users,             // users, people_20
    Shirt,             // shirt, shirt_20
    ChefHat,           // chef-hat, stove_20
    Utensils,          // utensils, food_20
    Cake,              // cake, food_cake_20
    Wine,              // wine, drink_wine_20
    Guitar,            // guitar, guitar_20
    BookOpen,          // book-open, book_open_20
    Briefcase,         // briefcase, briefcase_20
    GraduationCap,     // graduation-cap, hat_graduation_20
    Car,               // car, vehicle_car_20
    TreePalm,          // tree-palm, beach_20
    Tent,              // tent, tent_20
    Sprout,            // sprout, plant_grass_20
    Fish,              // fish, food_fish_20
    PawPrint,          // paw-print, animal_paw_print_20
    Gift,              // gift, gift_20
    PartyPopper,       // party-popper, balloon_20
    Crown,             // crown, crown_20
    Sunset,            // sunset, weather_sunny_low_20
    CloudRain,         // cloud-rain, weather_rain_20
    WandSparkles,      // wand-sparkles, wand_20
    PanelLeftOpen,     // panel-left-open, panel_left_20
    Ellipsis,          // ellipsis, more_horizontal_20
    ChevronUp,         // chevron-up, chevron_up_16
    FlaskConical,      // flask-conical, beaker_20
    FolderOpen,        // folder-open, folder_open_20
    Power,             // power, power_20
    Video,             // video, video_20
    SwatchBook,        // swatch-book, style_guide_20
    Settings2,         // settings-2, toolbox_20
    Plus,              // plus, add_circle_20
    Package,           // package, box_20
    Library,           // library, library_20
    GripVertical,      // grip-vertical, re_order_dots_vertical_20
    Pencil,            // pencil, edit_20
    Minus,             // minus, subtract_circle_20
    RefreshCw,         // refresh-cw, arrow_sync_16
    Send,              // send, send_20
    SunDim,            // sun-dim, circle_shadow_20
    PersonStanding,    // person-standing, person_standing_16
    CloudSun,          // cloud-sun, weather_partly_cloudy_day_20
    ArrowRight,        // arrow-right, arrow_right_16
    SunMoon,           // sun-moon, circle_half_fill_20
    Pipette,           // pipette, eyedropper_20
    Waves,             // waves, water_20
    ListFilter,        // list-filter, filter_20
    Clock,             // clock, clock_20
    Copy,              // copy, copy_20
    ArrowLeft,         // arrow-left, arrow_left_20
    CloudFog,          // cloud-fog, weather_fog_20
    Hourglass,         // hourglass, hourglass_20
    Globe,             // globe, globe_20
    CircleHelp,        // circle-question-mark, question_circle_20
    Share2,            // share-2, share_android_20
    FileText,          // file-text, document_text_20
    FileCode,          // file-code, document_code_20
    Droplets,          // droplets, weather_humidity_20
    Triangle,          // triangle, triangle_20
    CircleDot,         // circle-dot, radio_button_20
    Sparkle,           // sparkle, star_emphasis_20
    Circle,            // circle, circle_20
    Timer,             // timer, timer_20
    Wind,              // wind, weather_squalls_20
    Ruler,             // ruler, ruler_20
    Focus,             // focus, scan_person_20
    FileImage,         // file-image, document_image_20
    HardDrive,         // hard-drive, hard_drive_20
    Cpu,               // cpu, developer_board_20
    Zap,               // zap, flash_20
    Volume2,           // volume-2, speaker_2_20
    Languages,         // languages, local_language_20
    DoorOpen,          // door-open, door_arrow_right_20
    BrickWall,         // brick-wall, data_treemap_20
    LampWallUp,        // lamp-wall-up, lightbulb_circle_20
    Footprints,        // footprints, person_walking_20
    EyeOff,            // eye-off, eye_off_20
    MousePointer2,     // mouse-pointer-2, cursor_20
    CirclePlay,        // circle-play, play_circle_20
    Map,               // map, map_20
    MoveHorizontal,    // move-horizontal, arrow_bidirectional_left_right_20
    MoveVertical,      // move-vertical, arrow_bidirectional_up_down_20
    Archive,           // archive, archive_20
    FileSearch,        // file-search, document_search_20
    MemoryStick,       // memory-stick, ram_20
    Code,              // code, code_20
    Box,               // box, cube_20
    ImageDown,         // image-down, resize_image_20
    FileClock,         // file-clock, history_20
    Bell,              // bell, alert_20
    Component,         // component, shapes_20
    ScanSearch,        // scan-search, search_visual_20
    Building2,         // building-2, building_20
    Proportions,       // proportions, resize_20
    Folder,            // folder, folder_20
    Film,              // film, filmstrip_20
    Clapperboard,      // clapperboard, movies_and_tv_20
    BookImage,         // book-image, image_multiple_20
    PaintRoller,       // paint-roller, paint_brush_20
    Projector,         // projector, projection_screen_20
    SlidersVertical,   // sliders-vertical, data_histogram_20
    Grip,              // grip, grid_dots_20
    Tv,                // tv, tv_20
    ChartSpline,       // chart-spline, data_area_20
    Frame,             // frame, border_outside_thick_20
    Rows3,             // rows-3, layout_row_three_20
    Stairs,            // stairs, step_20
    Shield,            // shield, shield_20
    Scale,             // scale, scales_20
    Vignette,          // vignette, image_circle_20
    Scissors,          // scissors, cut_20
    Grid3x3,           // grid-3x3, table_20
    TreeDeciduous,     // tree-deciduous, tree_deciduous_20
    Headphones,        // headphones, headphones_20
    Move,              // move, arrow_move_20
    Road,              // road, road_20
    HousePlot,         // house-plot, real_estate_20
    Door,              // door, door_20
    WindowPanes,       // window-panes, layout_cell_four_20
    WaveSine,          // wave-sine, sine_wave_dots_20
    Equalizer,         // equalizer, data_bar_vertical_20
    Glasses,           // glasses, glasses_20
    FileVideo,         // file-video, video_clip_20
    Planet,            // planet, planet_20
    Horizon,           // horizon, weather_sunny_high_20
    StarOutline,       // star-outline, star_20_regular
    ImageSparkle,      // image-sparkle, image_sparkle_20
    Bounce,            // bounce, arrow_bounce_20
    Square,            // square, stop_20
    StepUp,            // step-up, add_16
    StepDown,          // step-down, subtract_16
    Checkerboard,      // checkerboard, transparency_square_20
    PhotoFilter,       // photo-filter, photo_filter_20
    ArrowUp,           // arrow-up, arrow_up_16
    ArrowDown,         // arrow-down, arrow_down_16
    Tablet,            // tablet, tablet_20
    WindowSun,         // window-sun, layout_cell_four_focus_top_left_20
    Beam,              // beam, flashlight_20
    Dust,              // dust, dust_20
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
