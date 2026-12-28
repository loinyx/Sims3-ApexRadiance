#!/usr/bin/perl
# Apex Radiance menu audit (read-only): reads the menu's code for what breaks its design (docs/ui.md "Keeping the design")
# before anything is drawn. Every finding says what to do. Exits with 1 when there is one.
#   perl tools/menu_audit.pl [repo]        the repository
#   perl tools/menu_audit.pl --self-test   every check finds its own mistake in tools/menu_check/audit_wrong.txt, and no more
use strict; use warnings;
use Cwd qw(abs_path);
use File::Basename qw(dirname);
use File::Find qw(find);

# What is known, counted per file. The counts only go down: one more is a finding, and so is a count left too high.
my %allowed = (
    # drawn with ImGui's own controls: the developer tools, mostly (and in apex_gui.cpp the link "Don't show again", docs/ui.md)
    raw_controls => {
        'features/frame_profiler.cpp' => 102, 'patches/night_terrain_relight_patch.cpp' => 43, 'apex_gui.cpp' => 41,
        'features/resource_cache.cpp' => 15, 'framework/patch_base.cpp' => 14, 'features/lot_lighting_motion.cpp' => 11,
        'features/fast_dxt.cpp' => 9, 'patches/depth_blur_patch.cpp' => 9, 'features/object_index.cpp' => 7,
        'patches/ambient_occlusion_patch.cpp' => 7, 'features/fast_refpack.cpp' => 6, 'features/scene_budget.cpp' => 5,
        'features/apex_capture.cpp' => 4, 'features/fast_cas.cpp' => 4, 'features/picture.cpp' => 4,
        'features/scene_dither.cpp' => 4, 'features/sky_light.cpp' => 4, 'patches/frame_capture_patch.cpp' => 4,
        'features/compositor_readback.cpp' => 3, 'features/deadline_slicing.cpp' => 3, 'features/light_probe.cpp' => 3,
        'features/memory_guard.cpp' => 3, 'patches/edge_smoothing_patch.cpp' => 3, 'patches/looks_patch.cpp' => 3,
        'features/fast_memory.cpp' => 2, 'features/room_light_queue.cpp' => 2,
        'patches/split_level_ground_light_patch.cpp' => 2, 'features/room_solve_share.cpp' => 1,
        'features/sun_shadows.cpp' => 1,
    },
    # the color mixer's hues, a screenshot's overlay and what the developer tools mark
    own_colors => {
        'features/picture.cpp' => 6, 'features/resource_cache.cpp' => 2, 'features/screen_control.cpp' => 2,
        'features/sky_light.cpp' => 2, 'apex_gui.cpp' => 1, 'features/fast_cas.cpp' => 1, 'features/fast_dxt.cpp' => 1,
        'features/fast_refpack.cpp' => 1, 'features/frame_profiler.cpp' => 1, 'features/object_index.cpp' => 1,
        'patches/looks_patch.cpp' => 1,
    },
    # the developer's aim over the game, and three developer tables
    bare_sizes => {
        'apex_gui.cpp' => 9, 'features/fast_cas.cpp' => 1, 'features/frame_profiler.cpp' => 1, 'features/lot_lighting_motion.cpp' => 1,
    },
    # texts of the developer tools, which stay in English
    untranslated => {
        'patches/night_terrain_relight_patch.cpp' => 23, 'features/frame_profiler.cpp' => 13, 'apex_gui.cpp' => 6,
        'patches/ambient_occlusion_patch.cpp' => 4, 'patches/depth_blur_patch.cpp' => 3,
        'patches/frame_capture_patch.cpp' => 3, 'features/light_probe.cpp' => 2, 'features/scene_dither.cpp' => 2,
        'patches/edge_smoothing_patch.cpp' => 2, 'features/compositor_readback.cpp' => 1, 'features/fast_dxt.cpp' => 1,
        'features/object_index.cpp' => 1, 'features/resource_cache.cpp' => 1,
    },
    # sliders of the developer tools
    units => {'features/deadline_slicing.cpp' => 2, 'features/frame_profiler.cpp' => 2, 'features/scene_budget.cpp' => 1},
    # to put right, not right as they are: the developer tools' texts, and some that the player reads (each needs its translations);
    # apex_gui.cpp counts its recommendations too, whole sentences that stay
    copy => {
        'apex_gui.cpp' => 34, 'patches/night_terrain_relight_patch.cpp' => 20, 'patches/ambient_occlusion_patch.cpp' => 4,
        'features/sky_light.cpp' => 3, 'patches/depth_blur_patch.cpp' => 3, 'patches/looks_patch.cpp' => 3,
        'features/compositor_readback.cpp' => 1, 'features/frame_profiler.cpp' => 1, 'features/light_probe.cpp' => 1,
        'features/picture.cpp' => 1, 'features/scene_dither.cpp' => 1, 'patches/edge_smoothing_patch.cpp' => 1,
        'patches/frame_capture_patch.cpp' => 1,
    },
);
# Features that a list leaves out on purpose
my $no_preset = 'docs/features/performance/README.md, Presets: applying one leaves it as it is';
my %not_in = (
    'Turn off Apex' => {FrameCapture => 'a developer tool'},
    'the presets' => {FrameCapture => 'a developer tool', map { $_ => $no_preset }
                      qw(PickSkipWhenStill DeadlineSlicing StringTableIndex LotDetailRange MapViewStreamingBlocker LotVisibilityOverride)},
);

# Cards of the search whose line is not the tile's: with that line nothing would find the feature by this word
my %own_line = ('Lighting' => 'neighborhood', 'Ambient Occlusion' => 'furniture', 'Depth Blur' => 'camera', 'Edge Smoothing' => 'jagged');

# What is saved, put in a preset or put back by hand: the struct (and the type of the fields meant, when not all are), then the
# functions that have to name every field of it
my @kept = (
    ['features/picture.h', 'PictureParams', 'features/picture.cpp', 'Picture::ParamsToToml', 'Picture::ParamsFromToml'],
    (map { ['features/apex_capture.h', $_, 'features/apex_capture.cpp', 'ToToml', 'FromToml'] } 'Settings', 'ScreenshotSettings', 'VideoSettings'),
    ['apex_config.h', 'UiSettings', 'apex_config.cpp', 'Save', 'LoadSettings'],
    ['features/screen_control.h', 'Settings', 'features/screen_control.cpp', 'SaveToToml', 'EnsureLoaded'],
    ['features/screen_control.h', 'Settings', 'apex_gui.cpp', 'SetDisplay', 'SetApexOff', 'ApplyFeatureStateForgetting'],
    ['apex_config.h', 'UiSettings', 'apex_gui.cpp', 'PutBackOwn'], # (Undo)
    ['apex_config.h', 'UiSettings KeyChord', 'apex_config.cpp', 'CaptureProfileState', 'ApplyFeatureState'],
);
my %not_kept = ('Save oopPlugins' => 'read only', 'LoadSettings screenshotShortcutEnabled' => 'no row shows it: an old "off" would hide the shortcut for good',
    map { ("PutBackOwn $_" => 'a preference of the menu, an answer or what was seen: its row or question offers no Undo') } qw(
        developerMode fontScale recommendS3SS startNote captureMaxMb captureMaxFolders welcomeDone keyChosen startProfileDone screenshotShortcutEnabled
        sidebarCollapsed testBuildSeen roomToSaveAsked restartHost oopPlugins s3ssTexturesAsked s3ppSpinAsked changelogSeen newRowsSeen language profileShortcuts));

# ---- reading C++ ----
my %file; # path => text
my $str = qr/"(?:[^"\\\n]|\\.)*"/;
my $word = qr/(?:$str|APEX_PRODUCT_(?:NAME|TAGLINE))/;
my $text = qr/$word(?:\s*$word)*/; # (literals one after another are one text)
my $piece; $piece = qr/[^()\[\]{}"',;]++|$str|'(?:[^'\\\n]|\\.)'|[(\[{](?:(??{$piece})|[,;])*+[)\]}]|'/;
my $name = qr/$str|(?:\w+::)*k[A-Z]\w*/; # "AmbientOcclusion", SkyLight::kName
my (%code, %value);
sub code { return $code{$_[0]} //= ($file{$_[0]} // '') =~ s{($str|'(?:[^'\\\n]|\\.)')|//[^\n]*}{$1 // ''}ger } # without comments
sub line { my ($d, $at) = @_; return 1 + (substr($$d, 0, $at) =~ tr/\n//) }
sub words { return join '', map { /^"(.*)"$/s ? $1 =~ s/\\x([0-9A-Fa-f]{2})/chr hex $1/ger : /NAME/ ? 'Apex Radiance' : 'for The Sims 3' } shift =~ /$word/g }
sub texts { return map { /^k/ ? !ref $value{$_} && $value{$_} // () : words($_) } (shift // '') =~ /(?:^|[?:(])\s*($text|k[A-Z]\w*)\s*(?=[:)]|$)/g } # "A", I18n::Tr("A"), x ? "A" : "B", kLine
sub args { # the arguments of the call (or the items of the list) that starts at $at
    my ($d, $at) = @_; my ($was, @a) = pos $$d;
    pos($$d) = $at;
    while ($$d =~ /\G((?:$piece)*+)([,)}])/gc) { push @a, $1; last if $2 ne ',' }
    pos($$d) = $was;
    return @a;
}
sub items { # what is in the list this argument names, written above in the file
    my ($d, $at, $arg) = @_;
    return $arg =~ /^\s*(\w+)\s*$/ && substr($$d, 0, $at) =~ /.*\b\Q$1\E\[\w*\]\s*=\s*\{/s ? grep { /\S/ } args($d, $+[0]) : ();
}
sub calls { # every call of these functions: [name, position of its arguments, the arguments]
    my ($d, $names) = @_; my @c;
    while ($$d =~ /(?<![\w:])(?:ApexUi::)?($names)\(/g) { push @c, [$1, pos $$d] }
    push @$_, args($d, $_->[1]) for @c;
    return @c;
}
sub differ { # two values written as numbers, or two members of a struct of defaults (kDefaults.reach, Params{}.reach): not the same?
    my @v = map { s/\s|(?<=\d)f\b//gr } @_;
    return $v[0] != $v[1] if 2 == grep { /^-?[\d.]+$/ } @v;
    my @m = map { /^(?:[a-zA-Z]\w*|Params\{\})\.(\w+)$/ || /^(true|false)$/ ? $1 : () } @v;
    return @m == 2 && $m[0] ne $m[1] && 1 != grep { /^(?:true|false)$/ } @m;
}
sub names { return map { /^"(.*)"$/ ? $1 : ref $value{$_} ? @{$value{$_}} : $value{$_} // () } (shift // '') =~ /$name/g } # the features a list names

# ---- findings ----
my %found;
sub add { my ($section, @what) = @_; $found{$section}{$_} = 1 for @what }
sub counted { # what a file may have a number of
    my ($section, $table, $file, $what, @hits) = @_;
    my $may = $allowed{$table}{$file} // 0;
    my $all = join $hits[0] =~ /^line/ ? ', ' : "\n        ", '', @hits if @hits;
    add($section, "$file: " . @hits . " $what, $may allowed:" . $all =~ s/^,//r) if @hits > $may;
    add($section, "$file: only " . @hits . " $what left: lower its count in tools/menu_audit.pl, $table") if @hits < $may;
}
sub need { # a list or a function the checks read: without it they would find nothing and say so
    my ($file, $what, $pattern) = @_;
    return $1 if code($file) =~ $pattern;
    add('audit', "$file: $what was not found: correct how tools/menu_audit.pl reads it");
    return '';
}

# Which arguments of a part are words: N a name (short, in sentence case), L a line, C and D the names and the lines of its choices,
# P prose (whole sentences)
my %words_of = (
    SwitchRow => 'N-L', SliderPercent => 'N---L', Slider => 'N', SegmentedRow => 'NL--C-D', SelectRow => 'NL--C-D',
    BeginControlRow => 'NL', ColorRow => 'NL', ColorField => 'NL', Checkbox => 'N', TabBar => '--C', CardGroup => 'N', CardGroupToggle => '-N',
    BeginAdvanced => '-NL', CardHeader => '-NL', CardStatusHeader => '-NL--NN', GalleryHeading => '-NN', PageTitle => 'NL', PageHeader => 'NL-----L',
    BreadcrumbHeader => '--NL', NavRow => '--NLL', ModalHeader => '-NLL', FeaturePageHeader => '-NL', FeatureBody => '--NL', FeatureBodyWith => '--NL',
    FeatureCard => '--NL', FeatureCardWith => '--NL', FeatureSwitchRow => '-NL', TextButton => 'NL', IconTextButton => 'N-L', IconButton => '--L',
    ActionMenuItem => 'N', LinkRow => '-N', SetNextRowBadge => 'NL', SetNextRowInfo => 'L', SetNextRowAction => '-L', IconNote => '-L',
    NoteAction => '-LN', TurnOnNote => 'L-N-L', ConfirmRow => 'LLN', ReportChange => 'L', ReportNotice => 'L', RowValue => 'N', Tooltip => 'L', MutedText => 'P',
    BeginGreyed => '-L', BeginNeeds => '-N', PushWhyGreyed => 'L', OffReason => 'N',
    FeatureTile => '--NL', ProfileChoiceRow => '--NL', FactRow => '-N', SaveChangesFooter => 'N', StatusHeader => 'N', Chip => 'N', Pill => 'N',
    PickerGroup => 'N', PickerEmpty => 'L', SearchField => '-L', NameField => '-L', BulletLine => 'P', AddText => '--P-P', 'I18n::Tr' => 'P', 'I18n::Trf' => 'P',
);
my @products = ('Apex', 'Apex Launcher', 'Apex Radiance', 'DXVK', 'FXAA', 'ReShade Effect Shader Toggler', 'SMAA', 'Steam Deck'); # (and the pages' names keep their capitals)
my $options = qr/unit|tooltip|leftLabel|rightLabel|valueText|holdTooltip|titleBadge|chipTooltip/;
my $not_ours = qr/\b(per-pixel|lightmaps?|texels?|vertex|dither\w*|mipmaps?|framebuffer|depth buffers?|HDR|bilateral|kernel|gamma|luminance|sRGB|rigs?|\w*colour\w*|behaviour|centred?|favourites?|neighbour\w*)\b/i;
my $units = qr/m|x/; # the same in every language
# (a label's or a line's words that say something)
sub telling { return grep { !/^(?:the|an?|on|off|or|of|and|to|in|it|its|this|is|for|with|turns?|makes?|shows?|uses?)$/ } map { s/s$//r } lc(shift) =~ /[a-z0-9'-]+/g }

sub audit {
    (%found, %code, %value) = ();
    my @src = sort grep { m{\.(?:cpp|h|hpp|inl|inc)$} && !m{^(?:i18n|tools)/} } keys %file;
    # what draws (a new file of ui/ is a page's own drawing until it is a part)
    my @pages = grep { !m{^ui/(?:widgets|violet_theme|icons|logo|i18n)\.} && code($_) =~ /\b(?:ApexUi|ImGui|ImDrawList)\b/ } @src;
    my $gui = code('apex_gui.cpp');

    add('audit', map { "$_ is counted in tools/menu_audit.pl and draws nothing: take it out" } grep { my $f = $_; !grep { $_ eq $f } @pages } map { keys %$_ } values %allowed);

    # the names of the features, and the lists of them
    my %lists;
    for my $f (@src) {
        my $space = '';
        for (code($f) =~ /\bnamespace \w[\w:]*\s*\{|\bk[A-Z]\w*(?:\[\])?\s*=\s*(?:$text|\{(?:\s*$name\s*,?)*\s*\});/g) {
            if (/^namespace ([\w:]+)/) { $space = "$1::"; next }
            my ($k, $v) = /^(\w+)[\[\]\s=]*(.*);$/s;
            if ($v =~ /^\{/) { $lists{$k} = $v } else { $value{$k} = $value{$space . $k} = words($v) }
        }
    }
    $value{$_} = [names($lists{$_})] for keys %lists;

    my $parts = code('ui/widgets.h') . $gui;
    add('audit', map { "$_() is in no header: correct %words_of in tools/menu_audit.pl" } grep { $parts !~ /\b$_\(/ } keys %words_of);

    # 1. words: every one has an entry (i18n/tr_*), every entry its translations, and the copy guidelines
    my (%tr, @tables);
    for my $f (sort grep { m{^i18n/(?:tr|lang)_} } keys %file) {
        my %has;
        for (code($f) =~ /\{\s*($text(?:\s*,\s*$text)*)\s*,?\s*\}/g) {
            my ($key, @to) = map { words($_) } /$text/g;
            add('language', "$f: \"$key\" is still in English") if $key =~ /\b[a-z]{2,}\b.*\b[a-z]{2,}\b/ && grep { $_ eq $key } @to;
            $has{$key} = 1 if @to == ($f =~ /tr_/ ? 3 : 1) && !grep { $_ eq '' } @to;
            $tr{$key} //= $f if $f =~ /tr_/;
        }
        push @tables, [$f, \%has];
    }
    for my $table (@tables) {
        my ($f, $has) = @$table;
        add('language', map { "$f: \"$_\"" } grep { !$has->{$_} && ($f =~ /lang_/ || $tr{$_} eq $f) } keys %tr);
        add('language', map { "$f: \"$_\" is in no i18n/tr_*.cpp any more: take it out" } grep { !$tr{$_} } keys %$has);
    }
    add('audit', 'i18n/lang_*.cpp: no translation was found: correct how tools/menu_audit.pl reads them') unless grep { $_->[0] =~ /lang_/ && %{$_->[1]} } @tables;
    my $proper = join '|', map { quotemeta } sort { length $b <=> length $a } (@products, need('apex_gui.cpp', 'kTiles', qr/kTiles\[\] = \{(.*?)^    \};/ms) =~ /\{"\w+", IconId::\w+, "([^"]*)"/g);
    for my $f (@pages) {
        my $d = code($f);
        my (%untranslated, %copy, %row_of);
        my $look = sub {
            my ($role, $t) = @_;
            (my $shown = $t) =~ s/##.*//s;
            return if $shown !~ /[A-Za-z]/ || $shown =~ /^(?:$proper|\w+(?:\.\w+)+)$/; # (or a setting's key, asked in a choice)
            my $most = {N => 32, L => 90}->{$role};
            utf8::decode(my $letters = $shown);
            $untranslated{"\"$shown\""} = 1 unless $tr{$t} || $tr{$shown};
            $copy{"\"$shown\" is over $most characters"} = 1 if $most && length $letters > $most;
            $copy{"\"$shown\" ends with a period or a colon"} = 1 if $most && $shown =~ /[^.]\.$|:$/;
            $copy{"\"$shown\" names a person: credits are in Settings > About and at the end of a feature's description"} = 1 if $shown =~ /\@\w/;
            $copy{"\"$shown\" has a technical or British word, $1"} = 1 if $shown =~ $not_ours;
            $copy{"\"$shown\" is not in sentence case"} = 1 if $role eq 'N' && $shown =~ s/$proper/X/gr =~ / [A-Z][a-z]+.* [A-Z][a-z]+|^\w+ [A-Z][a-z]+$|^[a-z]{2}|^[^a-z]*[A-Z]{4}[^a-z]*$/;
        };
        for my $c (calls(\$d, join '|', keys %words_of)) {
            my ($fn, $at, @a) = @$c;
            my @role = split //, $words_of{$fn};
            my ($named, $line, @long);
            for my $i (grep { $role[$_] ne '-' && defined $a[$_] } 0 .. $#role) {
                my @t = texts($a[$i]);
                if ($role[$i] =~ /[CD]/ and my @items = items(\$d, $at, $a[$i])) {
                    push @long, scalar @items;
                    @t = map { texts($_) } @items;
                }
                $look->($role[$i] =~ tr/CD/NL/r, $_) for @t;
                $named //= $t[0] if $role[$i] eq 'N';
                $line //= $t[0] if $role[$i] eq 'L';
            }
            push @long, $a[5] + 0 if @long && ($a[5] // '') =~ /^\s*\d+\s*$/;
            add('settings', "$f: line " . line(\$d, $at) . ": $a[0]: its names, its lines and its count of choices differ (" . join(', ', @long) . ')') if grep { $_ != $long[0] } @long;
            my $other = $fn =~ /^S\w+Row$|^Slider/ && $line && $named ? $row_of{$line} //= $named : $named;
            $copy{"\"$named\" and \"$other\" have the same line, \"$line\""} = 1 if defined $other && $named =~ s/##.*//r ne $other =~ s/##.*//r;
            my %said = map { $_ => 1 } telling(($named // '') =~ s/##.*//r);
            $copy{"\"$line\" says its name again (\"$named\")"} = 1 if %said && telling($line // '') && !grep { !$said{$_} } telling($line);
        }
        $look->('L', $_) for map { texts($_) } $d =~ /\.(?:$options)\s*=\s*((?:$piece)*+)/g;
        add('texts', map { "$f: a sentence joined from translated pieces, \"$_\" between two: one I18n::Trf text with {}" } $d =~ /\bI18n::Trf?\([^;{}]*?\+\s*"([\w ]+)"\s*\+\s*(?:std::string\()?I18n::Trf?\(/g);
        counted('texts', 'untranslated', $f, 'texts without an entry in i18n/tr_*.cpp (i18n/TRANSLATING.md)', sort keys %untranslated);
        counted('copy', 'copy', $f, 'texts to reword by the copy guidelines (docs/ui.md)', sort keys %copy);
        counted('texts', 'units', $f, 'numbers whose unit nobody translates (SliderOptions::unit, or I18n::Trf)',
                grep { !/^"%[-+ 0-9.]*l*[dufgi]\s?(?:$units)"$/ } $d =~ /("%[-+ 0-9.]*l*[dufgi](?:%%)?\s?[A-Za-z][^"%]*")/g);
    }

    # 2. settings: a page of docs/ that names the source has the key, the file's own ResetDefaults(), if it has one, puts it back, and
    # its row has the default, the range and the choices it was registered with
    my %at = (SwitchRow => [1, 3], Slider => [1, 4], SliderPercent => [1, 5], SegmentedRow => [3, 8], SelectRow => [3, 7]); # (a row's value, its default)
    my $rows = join '|', keys %at;
    my %limits; # "DepthBlur.strength" => its range, for the presets
    my %read; # how often a name is used other than by its address (what registers it, its row) and to be set
    for my $f (@src) { my $d = code($f) =~ s/&[\w.]+//gr; $read{$1}++ while $d =~ /\b(\w+)\b(?!\s*=[^=])/g }
    my @docs = map { $file{$_} } grep { /^docs\/.*\.md$/ } keys %file;
    for my $f (@src) {
        my $d = code($f);
        my ($reset) = $d =~ /\bResetDefaults\(\)\s*\{(.*?)\n    \}/s;
        my ($source) = $f =~ m{([^/]+)$};
        my @its = grep { /\b\Q$source\E\b/ } @docs;
        my (%key, %set); # (of this file)
        for my $c (calls(\$d, 'Register(?:Float|Int|Bool|Enum|NamedEnum)Setting')) {
            my ($fn, $at, $var, $key, @a) = @$c;
            next if $var =~ /\*\s*\w+$/; # (its declaration)
            ($key) = texts($key);
            if (!defined $key) { add('settings', "$f: line " . line(\$d, $at) . ": $fn: write its key as a text, for this audit to read"); next }
            add('settings', "$f: \"$key\" is not in the settings table of a page of docs/ that names $source") unless grep { /`[^`\n]*\b\Q$key\E\b[^`\n]*`/ } @its;
            add('settings', "$f: \"$key\" is not in camelCase") unless $key =~ /^[a-z][A-Za-z0-9]*$/;
            my $v = $var =~ s/[&\s]//gr;
            add('settings', "$f: nothing reads \"$key\", $v: its row changes nothing") if $v =~ /(\w+)(?:\[\w*\])?$/ && !$read{$1};
            add('settings', "$f: two settings are called \"$key\"") if $key{$key}++;
            add('settings', "$f: \"$key\" and \"$set{$v}{key}\" keep one value, $v") if $set{$v};
            $set{$v} = {key => $key, default => $a[$fn =~ /Float/ ? 1 : 0], $fn =~ /(Float)|Int/ ? (range => [@a[$1 ? (2, 3) : (1, 2)]]) : $fn =~ /Enum/ ? (choices => scalar(() = $a[2] =~ /$str/g)) : ()};
            my ($feature) = substr($d, 0, $at) =~ /.*:\s*\w+\(\s*($name)\s*,/s ? names($1) : '';
            $limits{"$feature.$key"} = $set{$v}{range} // [0, $set{$v}{choices} ? $set{$v}{choices} - 1 : 1];
            add('settings', "$f: ResetDefaults() puts \"$key\" at $1, not at its default,$set{$v}{default}") if ($reset // '') =~ /(?<![\w.])\Q$v\E\s*=\s*([^=;]+);/ && differ($1, $set{$v}{default});
            my @put = ($var =~ s/[&\s]|\[.*//gr); # g.p.shape, or a part of it: g.p = Params{}
            unshift @put, $put[0] =~ s/\.\w+$//r while $put[0] =~ /\./;
            add('settings', "$f: \"$key\" ($put[-1]) is not put back by ResetDefaults()") if defined $reset && !grep { $reset =~ /(?<![\w.])\Q$_\E(?:\[\w*\])?\s*=(?!=)/ } @put;
        }
        for my $c (calls(\$d, $rows)) {
            my ($fn, $at, @a) = @$c;
            my $v = ($a[$at{$fn}[0]] // '') =~ s/[&\s]//gr;
            my $here = "$f: line " . line(\$d, $at) . ": $a[0]";
            my $set = $set{$v};
            if (!$set) { # (a local is a view of a setting, and a file with no Register*Setting is in @kept)
                add('settings', "$here keeps $v, which nothing registers: it is not saved") if %set && $v =~ /^g_|\.|_$/ && substr($d, 0, $at) =~ /\|= (?:ApexUi::)?\w+\($/;
                next;
            }
            my $default = $a[$at{$fn}[1]];
            if ($fn eq 'Slider') { # (its options: here, or in the lines above)
                my $o = ($default // '') =~ /^\s*(\w+)\s*$/ && substr($d, 0, $at) =~ /\bSliderOptions $1\b(?!.*\bSliderOptions )(.*)/s ? $1 : $default // '';
                ($default) = $o =~ /.*\bdefaultValue\s*=\s*([^;,}]+)/s;
            }
            add('settings', "$here has no default (no changed dot, no Reset)") unless defined $default;
            add('settings', "$here: its default,$default, is not the registered one,$set->{default}") if defined $default && differ($default, $set->{default});
            add('settings', "$here goes from$a[2] to$a[3], its setting from$set->{range}[0] to$set->{range}[1]") if $fn =~ /^Slider/ && $set->{range} && (differ($a[2], $set->{range}[0]) || differ($a[3], $set->{range}[1]));
            my $choices = $set->{choices} ? () = items(\$d, $at, $a[4]) : 0;
            add('settings', "$here has $choices choices, its setting $set->{choices}") if $choices && $choices != $set->{choices};
            add('settings', "$here: nothing asks whether it was changed, so it is not saved") if substr($d, 0, $at) =~ /[;{}]\s*(?:ApexUi::)?\w+\($/;
        }
        while ($d =~ /^((?:    )?)(?!namespace|class|struct)\w[^\n;]*\{\n.*?^\1\}/msg) {
            my ($start, $function) = ($-[0], $&);
            my ($changed) = $function =~ /\b(\w+) \|= (?:ApexUi::)?(?:$rows)\(/ or next;
            add('settings', "$f: line " . line(\$d, $start) . ": nothing asks whether a row of this function was changed (if ($changed) NotifySettingChanged())")
                if $function =~ s/\b$changed \|?= //gr !~ /\b$changed\b/;
        }
        add('settings', "$f: SetChangeReporting(false) without its SetChangeReporting(true), or the other way round: no later change offers Undo")
            if (() = $d =~ /\bSetChangeReporting\(false\)/g) != (() = $d =~ /\bSetChangeReporting\(true\)/g);
    }

    for (@kept) { # what is saved or put back by hand
        my ($header, $of, $f, @functions) = @$_;
        my ($struct, $type) = (split(/ /, $of), '[\w:]+(?:<.*>)?');
        my ($fields) = ($file{$header} // '') =~ /^struct $struct \{[^\n]*\n(.*?)^\};/ms;
        add('audit', "$header: struct $struct was not found: correct \@kept in tools/menu_audit.pl") unless $fields;
        my @fields = map { map { /^\s*([a-z]\w*)/ } split /,/ } map { m{//.*\bnot saved} ? () : s{\{[^{}]*\}|=[^,;]*|//.*}{}gr =~ /^    (?!static|bool operator)$type\s+(\w[^()]*);/ } split /\n/, $fields // '';
        for my $fn (@functions) {
            my $body = need($f, "$fn()", qr/^[\w:]+ \Q$fn\E\([^;\n]*\{\n(.*?)^\}/ms);
            $body .= code($f) =~ /\b\Q$_\E\[\] = \{(.*?)\};/s ? $1 : '' for $body =~ /: (k[A-Z]\w*)\)/g; # (for each of a list)
            my $times = $fn =~ /^Set/ ? 2 : 1; # (it remembers them and puts them back)
            my @left_out = $body ? grep { $times > (() = $body =~ /(?:\.|::)$_\b/g) } @fields : ();
            add('settings', map { "$f: $fn() leaves $struct\::$_ out" } grep { !$not_kept{"$fn $_"} } @left_out);
        }
    }
    {   # the built-in presets: the same settings in each, with values the feature takes
        my (%has, %in, $preset, $feature);
        for (split /\n/, $file{'apex_presets.cpp'} // '') {
            if (/(\w+) = R"toml\(/) { ($preset, $feature) = $1 }
            elsif (/^\[(?:patches\.)?([\w.]+)\]/) { $feature = $1 }
            elsif ($preset && $feature && /^(\w+) = (\S+)/) {
                my ($set, $to) = ("$feature.$1", $2);
                $has{$preset}{$set} = $in{$set} = 1;
                next if $set =~ /^qol\.|\.(?:enabled|revisao)$/; # (not registered)
                if (my $may = $limits{$set}) {
                    my ($least, $most) = map { /^\s*(-?[\d.]+)f?\s*$/ } @$may;
                    add('settings', "apex_presets.cpp: $preset puts $set at $to, outside its range") if defined $most && $to =~ /^-?[\d.]+$/ && ($to < $least || $to > $most);
                } else {
                    add('settings', "apex_presets.cpp: $preset has $set, which nothing registers (a renamed key loses every player's value)");
                }
            }
        }
        for my $p (sort keys %has) { add('settings', map { "apex_presets.cpp: $p leaves $_ out, which another preset has" } grep { !$has{$p}{$_} } keys %in) }
    }

    # 3. icons: no row of a card has its header's icon, no two rows share one, no row has the icon of its own button. A row's icon
    # is its own, else that of ui/row_icons.h. (Not a state's mark, and not rows of one kind that the icon's color tells apart.)
    my %row_icon = need('ui/row_icons.h', 'kRowIcons', qr/kRowIcons\[\] = \{(.*?)^\};/ms) =~ /\{($str),\s*IconId::(\w+)\}/g;
    %row_icon = map { words($_) => $row_icon{$_} } keys %row_icon;
    my %written = map { ($_ => 1, s/##.*//r => 1) } map { code($_) =~ /"((?:[^"\\\n]|\\.)*)"/g } grep { $_ ne 'ui/row_icons.h' } @src;
    add('icons', map { "ui/row_icons.h: no row is called \"$_\" any more: take it out, and its texts out of every i18n/ table" } grep { !$written{$_} } keys %row_icon);
    my $not_rows = qr/^(?:CardGroup|CardGroupToggle|GroupLabel|IconNote|NoteAction|LinkRow|MutedText|Tooltip|BeginGreyed|BeginNeeds|PushWhyGreyed|OffReason|\w+Why|TextButton|IconTextButton|IconButton|ButtonWidth|ReportChange|Tr|Trf|TrLabel|SetNext\w+|PushID|OpenPopup|OpenActionMenu|ActionMenuItem|BeginAdvanced|BeginCard|GalleryHeading|NavRow|Checkbox|if|for|while|switch|return|sizeof)$/;
    for my $f (@pages) {
        my $d = code($f);
        my ($card, $head, $row, $row_has, %by) = ('', '', '', '');
        # a card ends at EndCard, at the next header, at another tab's case and at the function's end
        while ($d =~ /\b(EndCard)\(|^(\}|    \})|\b(case\s+\w+|default)\s*:|\b(EndControlRow)\(|\b(\w+)\((?=\s*(?:[\w:]+\s*,\s*)?(?:$str|(?:ApexUi::)?IconId::))/mg) {
            if (!defined $4 && !defined $5) { ($card, $head, $row, %by) = ('', '', ''); next }
            if (defined $4) { $row = ''; next }
            my $fn = $5;
            my @a = grep { !/^\s*\[/ } args(\$d, pos $d); # (a lambda's own calls come next)
            my ($own) = map { /\bIconId::(\w+)/ } @a;
            if ($fn eq 'IconTextButton') {
                add('icons', "$f: \"$row\" has the icon of its button " . $a[0] . ", $own") if $row ne '' && ($own // '') eq $row_has && $a[0] !~ /^"##/;
            }
            if ($fn =~ /^(?:Card(?:Status)?Header|CardTop|card)$/) {
                ($card) = map { texts($_) } @a[($a[0] =~ /IconId/ ? 1 : 2) .. $#a];
                ($head, $row, %by) = ($own // '', '');
                next;
            }
            next if $fn =~ $not_rows || !defined $a[0];
            my ($label, $second) = map { s/##.*//sr } map { texts($_) } @a[0 .. ($#a ? 1 : 0)]; # (first, or after the feature's name)
            next unless defined $label;
            $label = $second if !$row_icon{$label} && defined $second && $a[0] =~ /^\s*$str\s*$/; # (a style row: its key, then its label)
            my $icon = $own // $row_icon{$label} // next;
            ($row, $row_has) = ($label, $icon) if $fn eq 'BeginControlRow';
            next if $icon =~ /^(?:None|CircleCheck)$/;
            add('icons', "$f: \"$label\" has its card's icon, $icon (\"$card\")") if $icon eq $head;
            (my $kind = $label) =~ s/^(?:Red|Green|Blue) (?=dye|curve)//;
            add('icons', "$f: \"$label\" and \"$by{$icon}\" share $icon" . ($card ? " (\"$card\")" : '')) if defined $by{$icon} && $by{$icon} !~ /^(?:(?:Red|Green|Blue) )?\Q$kind\E$/;
            $by{$icon} //= $label;
        }
        for my $c (calls(\$d, 'SwitchRow|Slider|SliderPercent|SegmentedRow|SelectRow|BeginControlRow|ColorField|ColorRow|FeatureSwitchRow')) {
            my ($fn, $at, @a) = @$c;
            shift @a if $fn eq 'FeatureSwitchRow'; # (first the feature's name)
            my ($label) = map { s/##.*//sr } texts($a[0]);
            next if !defined $label || $label eq '' || $row_icon{$label} || "@a" =~ /IconId::/;
            my $o = ($a[4] // '') =~ /^\s*(\w+)\s*$/ ? $1 : ''; # (a slider's options)
            next if $o && substr($d, 0, $at) =~ /\bSliderOptions $o\b(?!.*\bSliderOptions )(.*)/s && $1 =~ /\b$o\.icon\s*=/;
            add('icons', "$f: \"$label\" has no icon: add it to ui/row_icons.h, or pass IconId::None where no row of the card has one");
        }
    }
    {   # no filter of the Color page has the icon of its family's heading
        my @heads = need('features/picture.cpp', 'kFamilyIcons', qr/kFamilyIcons\[\]\s*=\s*\{([^}]*)\}/) =~ /IconId::(\w+)/g;
        my $d = code('features/picture.cpp');
        my %family = $d =~ /\{"([^"]+)", &q\.\w+, (\d)\}/g;
        while ($d =~ /\bcard\("\w+", IconId::(\w+), "([^"]+)"/g) {
            add('icons', "features/picture.cpp: \"$2\" has its heading's icon, $1") if defined $family{$2} && $heads[$family{$2}] eq $1;
        }
    }

    # 4. the design system: pages are made of ApexUi's parts and VioletTheme's colors
    my $control = qr/\bImGui::(?:Text(?:Unformatted|Wrapped|Disabled|Colored)?|(?:Small)?Button|ImageButton|Checkbox|RadioButton|(?:Begin)?Combo|(?:V?Slider|Drag|Input|Color)\w+|(?:Begin)?ListBox|Selectable|ArrowButton|TextLink\w*|TextV|TextAligned|Image(?:WithBg)?|Columns|CollapsingHeader|TreeNode\w*|BeginTab\w*|BeginTable|Separator\w*|Bullet\w*|LabelText|Spacing|NewLine|ProgressBar|MenuItem|BeginMenu\w*|SetWindowFontScale|SetTooltip|SetItemTooltip|BeginTooltip|PlotLines|PlotHistogram)\s*\(/;
    my $number = qr{[\d.]+f?(?:\s*/\s*[\d.]+f?)?};
    my $color = qr/\bIM_COL32\w*\(|\bIm(?:Vec4|Color)(?:\s+\w+)?\s*[({]\s*$number\s*(?:,\s*$number\s*){2,3}[)}]|\bImColor::HSV|\bColorConvertHSV/;
    my $pixels = qr/(?:^|[-+(])\s*(?:[2-9]|\d\d+)(?:\.\d*)?f?\s*$/; # (a hairline is 1; the rest follows the text size)
    my $row = qr/\w*Row|SliderPercent|Slider|ColorField|CardGroup/;
    for my $f (@pages) {
        my $d = code($f);
        my $lines = sub { my @l; push @l, 'line ' . line(\$d, $-[0]) while $d =~ /$_[0]/g; return @l };
        counted('system', 'raw_controls', $f, 'raw ImGui controls (use ApexUi::, ui/widgets.h)', $lines->($control));
        counted('system', 'own_colors', $f, 'colors of its own (use VioletTheme::k*)', $lines->($color));
        counted('system', 'bare_sizes', $f, 'sizes in pixels (multiply them by ApexUi::Unit())', map { 'line ' . line(\$d, $_->[1]) } grep {
            my ($fn, $at, @a) = @$_;
            $fn =~ /^Add/ ? grep { /^\s*(?:[3-9]|\d\d+)\.\d*f\s*$/ } @a[1 .. $#a] : grep { /$pixels/ } @a;
        } calls(\$d, 'ImVec2|Gap|ImGui::(?:SetNextItemWidth|SameLine|SetCursorPos[XY]|Indent|PushFont|PushStyleVar[XY]?)|AddRect(?:Filled)?|AddCircle'));
        add('system', "$f: ImGui under another name (write ImGui:: or, better, ApexUi::)")
            if $d =~ /\busing\s+(?:namespace\s+)?(?:::)?ImGui\b|\bnamespace\s+\w+\s*=\s*(?:::)?ImGui\b|^[ \t]*#[ \t]*define\b[^\n]*\bImGui\b/m;
        while ($d =~ /(?:(?:\b(?:Col|PushStyleColor|GetColorU32|ApexUi::\w+)|->Add\w+)\([^;{]*?|\b(?:unsigned|ImU32)\s+\w+\s*=\s*)\b(0x(?:[0-9A-Fa-f]{8}|[0-9A-Fa-f]{6}))\b/g) {
            add('system', "$f: line " . line(\$d, $-[1]) . ": a color written as a number, $1 (use VioletTheme::k*)");
        }
        add('system', "$f: ColorRow shows a shader file's own numbers, for patches/looks_patch.cpp: use ColorField") if calls(\$d, 'ColorRow') && $f ne 'patches/looks_patch.cpp';
        # rare settings go last: no row of the card after the fold's end
        my $folded = 0;
        while ($d =~ /\b(EndAdvanced)\(\);\s*\}|\b(?:BeginAdvanced|BeginCard|EndCard)\(|\bcase\b|^(?:    )?\}|^    \}\);|\bApexUi::(?:$row)\(\s*($str)/mg) {
            add('system', "$f: line " . line(\$d, $-[0]) . ": $2 comes after the card's Advanced: put it before the fold") if $folded && defined $2;
            $folded = defined $1;
        }
    }

    # 5. every list has it: the project every source, the menu every page, and the lists of features every feature
    my $project = ($file{'ApexRadiance.vcxproj'} // '') =~ s{\\}{/}gr;
    add('lists', map { "$_ is not in ApexRadiance.vcxproj" } grep { m{\.cpp$} && !m{^(?:tools|native)/} && $project !~ /Include="\Q$_\E"/ } keys %file);
    add('lists', map { "ApexRadiance.vcxproj: no file is called \"" . s/([^ -~])/sprintf '\\x%02X', ord $1/ger . '"' } grep { m{^(?:features|framework|i18n|patches|ui)\b.*\.(?:cpp|h)$} && !defined $file{$_} } $project =~ /Include="([^"]*)"/g);

    my $places = need('apex_gui.cpp', 'Workspaces()', qr/^const std::vector<Workspace>& Workspaces\(\) \{(.*?)^\}/ms);
    for my $page (need('apex_gui.cpp', 'enum Page', qr/enum Page : int \{([^}]*)\}/) =~ /\w+/g) {
        add('lists', "apex_gui.cpp: $page is never drawn: give DrawPage() a case for it") unless $page eq 'PageOverview' || $gui =~ /\bcase $page:/;
        add('lists', "apex_gui.cpp: $page has no place in Workspaces(): there is no way to open it") unless $places =~ /\{$page,/;
    }
    my @tiles = map { [args(\$_, 1)] } need('apex_gui.cpp', 'kTiles', qr/kTiles\[\] = \{(.*?)^    \};/ms) =~ /^\s*(\{.*\}),/mg;
    my @groups = map { [names($_)] } need('apex_gui.cpp', 'kGroups', qr/kGroups\[\] = \{(.*?)^    \};/ms) =~ /\{(\s*".*?)\}/g;
    for my $tile (@tiles) {
        my ($id) = texts($tile->[0]);
        add('lists', "apex_gui.cpp: the tile \"$id\" is in no group of HomeTiles(), so it is never drawn (kGroups)") unless grep { $_ eq $id } map { @$_ } @groups;
        my ($icon, $page) = map { s/\s//gr } @$tile[1, 4];
        add('lists', "apex_gui.cpp: the tile \"$id\" has another page, icon or name than its place in Workspaces() ($page, $icon,$tile->[2])") unless $places =~ /\{$page,[^"]*\Q$icon\E,\Q$tile->[2]\E|\Q$icon\E,\Q$tile->[2]\E,\s*\{\{$page,/;
    }
    add('lists', map { "apex_gui.cpp: HomeTiles() has \"$_\", which is no tile (kGroups)" } grep { my $g = $_; !grep { (texts($_->[0]))[0] eq $g } @tiles } map { @$_ } @groups);
    my @parts = map { [args(\$_, 1)] } need('apex_gui.cpp', 'SearchParts()', qr/^const SearchPart\* SearchParts\(.*? kParts\[\] = \{(.*?)^    \};/ms) =~ /^\s*(\{.*\}),/mg;
    for my $part (@parts) {
        my $page = $part->[2] =~ s/\s//gr;
        add('lists', "apex_gui.cpp: SearchParts() calls $page $part->[0], not as Workspaces() does") unless $places =~ /\{$page,[^"]*\Q$part->[0]\E|\Q$part->[0]\E,\s*\{\{$page,/;
    }
    for my $c (calls(\$gui, 'TabBar')) {
        my ($id, @names) = ($c->[2], map { texts($_) } items(\$gui, $c->[1], $c->[4]));
        add('lists', map { "apex_gui.cpp: Workspaces() has no part \"$_\", a tab of $id: the places column shows it instead of the tabs" } grep { $places !~ /, "\Q$_\E"/ } @names) unless $id =~ /Developer/;
    }
    # a copied line that still does what the line it came from does
    my %once = (
        'SearchParts() draws' => [map { $_->[5] =~ /^\s*(\w+)\s*$/ } @parts],
        'DrawPage() draws' => [$gui =~ /^    case Page\w+: (\w+)\(\); break;/mg],
        'kTiles switches' => [map { $_->[8] =~ /^\s*(\w+Set)\s*$/ } @tiles],
        'APEX_PATCH_TILE() switches' => [map { names($_->[3]) } calls(\$gui, 'APEX_PATCH_TILE')],
        'FeaturePageHeader() switches' => [map { names($_->[2]) } calls(\$gui, 'FeaturePageHeader')],
    );
    for my $what (keys %once) { my %n; add('lists', map { "apex_gui.cpp: $what $_ in two places: a copied line?" } grep { $n{$_}++ } @{$once{$what}}) }

    # what a preset's "What changes" calls the features that are a row
    my %called = map { my ($n, $label) = /(.*),\s*($str)/; map { $_ => $label } names($n) } need('apex_gui.cpp', 'kSwitchNames', qr/kSwitchNames\[\]\s*=\s*\{(.*?)^\};/ms) =~ /\{([^{}]*)\}/g;
    for my $c (calls(\$gui, 'FeatureSwitchRow')) {
        my ($row) = $c->[3] =~ /($str)/;
        add('lists', map { "apex_gui.cpp: a preset's changes do not call $_ $row, as its row does (kSwitchNames)" } grep { ($called{$_} // '') ne $row } names($c->[2])) if $row;
    }

    # What's new: every line in every language, and for each highlight its line, its icon and "<page>|<row>", the setting it opens
    my $log = code('apex_changelog.cpp');
    my %of; # "500" => its lists
    while ($log =~ /\bk(\w+?)((?:Highlight|Target)\w*)?\[\] = \{([^{}]*),\s*nullptr\s*\}|\{"\d+\.\d+\.0", "[^"]*",(.*?)\}/gs) {
        my ($version, $kind, $lines) = map { $_ // '' } $1, $2, $3 // $4;
        my @lines = map { words($_) } $lines =~ /$text/g;
        $of{$version}{$kind} = \@lines if $kind;
        add('texts', map { "apex_changelog.cpp: \"$_\" has no entry in i18n/tr_*.cpp" } grep { /\w/ && !$tr{$_} } @lines) unless $kind =~ /Targets|Icons/;
    }
    my @stops = need('apex_gui.cpp', 'kTour', qr/^const TourStop kTour\[\] = \{(.*?)^\};/ms) =~ /\{"([\w-]+)"/g;
    my %icon = map { $_ => 1 } ($file{'ui/icons.h'} // '') =~ m{^    \w+,\s*// ([\w-]+),}mg;
    for my $version (sort keys %of) {
        my %has = %{$of{$version}};
        add('lists', map { "apex_changelog.cpp: k$version$_ has " . @{$has{$_}} . " items for " . @{$has{Highlights} // []} . " highlights" } grep { @{$has{$_}} != @{$has{Highlights} // []} } keys %has);
        add('lists', map { "apex_changelog.cpp: no icon is called \"$_\" (ui/icons.h)" } grep { !$icon{$_} } @{$has{HighlightIcons} // []});
        for (grep { $_ ne '' } @{$has{Targets} // []}) {
            my ($stop, $label) = split /\|/;
            add('lists', "apex_changelog.cpp: \"$_\" opens nothing: no page of kTour or no row has that name") unless grep({ $_ eq $stop } @stops) && grep { code($_) =~ /"\Q$label\E["#]/ } @pages;
        }
    }

    my %in = ( # what a feature has to be in, besides its page
        'Turn off Apex' => ['add it to kOverviewMainPatches or another list of SetApexOff(), apex_gui.cpp', need('apex_gui.cpp', 'SetApexOff()', qr/^void SetApexOff\(bool off\) \{(.*?)^    if \(off\)/ms)],
        'the presets' => ['give it its part in FeaturePart(), apex_config.cpp', need('apex_config.cpp', 'FeaturePart()', qr/^unsigned FeaturePart\(.*?\{(.*?)^\}/ms)],
        'Compare with the game' => ['add it to the list in ToggleCompare(), apex_gui.cpp', need('apex_gui.cpp', "ToggleCompare()'s list", qr/^void ToggleCompare\(\) \{.*?for \(const char\* name : \{(.*?)\}\)/ms)],
    );
    my %feature;
    for my $f (@src) {
        my $d = code($f);
        for my $c (calls(\$d, '(?<!define )APEX_REGISTER_FEATURE')) {
            my ($class, $about) = ($c->[2], "@$c[3 .. $#$c]" =~ /\.description\s*=\s*($text)/);
            $about = words($about // '');
            add('lists', "$f: the description of $class does not end with \"Part of Apex Radiance. Credits: \@loinyx\"") unless $about =~ /Part of (?:[\w &]+ in )?Apex Radiance\. Credits: \@loinyx$/;
            add('texts', "$f: the description of $class has no entry in i18n/tr_*.cpp") unless $tr{$about} || "@$c" =~ /\(developer\)/;
            my ($feature) = $d =~ /\b\Q$class\E\([^)]*\)\s*:\s*\w+\(\s*($name)\s*,/ ? names($1) : ();
            if (defined $feature) { $feature{$feature} = 1 } else { add('audit', "$f: the name of the feature $class was not found: correct how tools/menu_audit.pl reads it") }
        }
    }
    my %paged = map { $_ => 1 } map { names($_->[2]) } calls(\$gui, 'FeaturePageHeader');
    $paged{$_} = 1 for map { names($_->[3]) } calls(\$gui, 'APEX_PATCH_TILE');
    for my $where (keys %in) {
        my ($do, $list) = @{$in{$where}};
        my %has = map { $_ => 1 } names($list);
        my @left_out = grep { !$has{$_} && !$not_in{$where}{$_} } keys %{$where =~ /^Compare/ ? \%paged : \%feature};
        add('lists', map { "$_ is not in $where: $do (or list it with the reason in %not_in, tools/menu_audit.pl)" } @left_out);
        add('lists', map { "$_ is in $where, but no feature is called that: take it out" } grep { !$feature{$_} } keys %has);
        add('lists', map { "$_ is in $where, or gone: take it out of %not_in in tools/menu_audit.pl" } grep { $has{$_} || !$feature{$_} } keys %{$not_in{$where}});
    }
    for my $c (calls(\$gui, 'Find|PageHeader|FeaturePageHeader|FeatureBody(?:With)?|FeatureCard(?:With)?|FeatureSwitchRow|APEX_PATCH_TILE')) {
        my ($fn, $at, @a) = @$c;
        my ($it) = map { names($_) } grep { /^\s*$name\s*$/ } $fn eq 'PageHeader' ? () : $a[$fn eq 'APEX_PATCH_TILE' ? 1 : 0] // '';
        add('lists', "apex_gui.cpp: line " . line(\$gui, $at) . ": no feature is called \"$it\"") if defined $it && !$feature{$it};
        my ($title, $says) = map { texts($_) } $fn eq 'PageHeader' ? @a[0, 1] : $fn =~ /PageHeader|SwitchRow/ ? @a[1, 2] : @a[2, 3];
        next unless $fn =~ /PageHeader|Body|CardWith/ && defined $says; # (one line for the page, its tile and its card in the search)
        my $same = grep { join("\n", map { texts($_) } @$_[2, 3]) eq "$title\n$says" } @tiles;
        my $own = $fn !~ /PageHeader/ && defined $own_line{$title} && index($says, $own_line{$title}) >= 0;
        my $here = 'apex_gui.cpp: line ' . line(\$gui, $at);
        add('lists', "$here: no tile on Home says \"$title\", \"$says\": write the same name and line in kTiles") unless $same || $own;
        add('lists', "$here: \"$title\" says what its tile says: take it out of %own_line in tools/menu_audit.pl") if $same && $own;
    }
}

my @sections = (
    [texts => 'Texts without a translation (i18n/TRANSLATING.md)'],
    [language => 'Texts a language lacks (i18n/TRANSLATING.md)'],
    [copy => 'Texts against the copy guidelines (docs/ui.md "Copy guidelines")'],
    [settings => 'Settings not in docs/, not saved, or not put back as their row says'],
    [icons => 'Icons a card repeats or lacks (give the row its own, ui/row_icons.h)'],
    [system => 'Outside the design system (docs/ui.md "Keeping the design")'],
    [lists => 'Pages, features and sources a list lacks'],
    [audit => 'What this audit can no longer read'],
);
my $here = abs_path(dirname(__FILE__));
sub read_file { my ($path) = @_; open my $h, '<:raw', $path or die "cannot read $path: $!\n"; local $/; return <$h> =~ s/\r//gr }

if (($ARGV[0] // '') eq '--self-test') {
    # "=== path" starts a file; "//! words" after a mistake: the audit says these words once, and nothing that no "//!" expects
    my ($path, @expected);
    for (split /^/, read_file("$here/menu_check/audit_wrong.txt")) {
        if (/^=== (\S+)/) { $path = $1; $file{$path} = ''; next }
        next unless defined $path;
        push @expected, map { s/\s+$//r } split m{\s*//!\s*}, $1 if s{\s*//!\s*(.*)}{};
        $file{$path} .= $_;
    }
    $file{'ui/widgets.h'} = join '', map { "bool $_();\n" } grep { $_ ne 'NavRow' } keys %words_of;
    push @expected, 'NavRow() is in no header';
    %allowed = (raw_controls => {'features/fewer.cpp' => 1, 'features/gone.cpp' => 1});
    %own_line = ('Good Feature' => 'French', 'Lost Feature' => 'line');
    %not_in = ('the presets' => {OnPurpose => 'the reason', Stale => 'the reason'});
    @kept = (['features/kept.h', 'Kept', 'features/kept.cpp', 'Write', 'Read', 'SetKept'], ['features/kept.h', 'Kept KeyChord', 'features/kept.cpp', 'Apply']);
    %not_kept = ('Write names' => 'the reason');
    audit();
    my @said = map { my ($what, @each) = split /\n\s*/; @each ? @each : $what } map { sort keys %{$found{$_->[0]}} } @sections;
    my @failed;
    for my $e (@expected) {
        my @hits = grep { index($said[$_], $e) >= 0 } 0 .. $#said;
        push @failed, @hits ? "expected once, found " . @hits . " times: $e" : "not found: $e" if @hits != 1;
        splice @said, $hits[0], 1 if @hits == 1;
    }
    push @failed, map { "not expected: $_" } @said;
    %file = ();
    audit();
    for my $e ('kTiles was not found', 'no translation was found') {
        push @failed, "an empty repository passes without: $e" unless grep { /\Q$e\E/ } keys %{$found{audit}};
    }
    print map { "$_\n" } @failed;
    print @failed ? 'The self-test failed: ' . @failed . "\n" : @expected . " mistakes, each found once\n";
    exit(@failed ? 1 : 0);
}

my $repo = $ARGV[0] // "$here/..";
chdir $repo or die "no repository at $repo\n";
find({no_chdir => 1, wanted => sub {
    (my $path = $_) =~ s{^\./}{};
    if (-d $_) { $File::Find::prune = 1 if $path =~ m{^(?:\.git|outputs|work|third_party|\.claude|\.codex|\.agents|installer|Release|Public|vcpkg\w*|x64|packages|tools)$}; return }
    $file{$path} = read_file($_) if $path =~ m{\.(?:cpp|h|hpp|inl|inc)$|^docs/.*\.md$|^ApexRadiance\.vcxproj$};
}}, '.');
audit();
my $count = 0;
for my $s (@sections) {
    my @l = sort keys %{$found{$s->[0]}};
    $count += @l;
    print "== $s->[1]: " . @l . "\n", map { "   $_\n" } @l;
}
print '(Known and counted at the top of this script: ', join(', ', map { my $n = 0; $n += $_ for values %{$allowed{$_}}; "$_ $n" } sort keys %allowed), ")\n";
print "(Texts put together while the game runs are not seen here: tools/menu_check draws them.)\n";
exit($count ? 1 : 0);
