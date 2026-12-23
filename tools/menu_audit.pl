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

# ---- reading C++ ----
my %file; # path => text
my $str = qr/"(?:[^"\\\n]|\\.)*"/;
my $word = qr/(?:$str|APEX_PRODUCT_NAME)/;
my $text = qr/$word(?:\s*$word)*/; # (literals one after another are one text)
my $piece; $piece = qr/[^()\[\]{}"',;]++|$str|'(?:[^'\\\n]|\\.)'|[(\[{](?:(??{$piece})|[,;])*+[)\]}]|'/;
my $name = qr/$str|(?:\w+::)*k[A-Z]\w*/; # "AmbientOcclusion", SkyLight::kName
my (%code, %value);
sub code { return $code{$_[0]} //= ($file{$_[0]} // '') =~ s{($str|'(?:[^'\\\n]|\\.)')|//[^\n]*}{$1 // ''}ger } # without comments
sub line { my ($d, $at) = @_; return 1 + (substr($$d, 0, $at) =~ tr/\n//) }
sub words { return join '', map { /^"(.*)"$/s ? $1 =~ s/\\x([0-9A-Fa-f]{2})/chr hex $1/ger : 'Apex Radiance' } shift =~ /$word/g }
sub texts { return map { /^k/ ? !ref $value{$_} && $value{$_} // () : words($_) } (shift // '') =~ /(?:^|[?:(])\s*($text|k[A-Z]\w*)\s*(?=[:)]|$)/g } # "A", I18n::Tr("A"), x ? "A" : "B", kLine
sub args { # the arguments of the call (or the items of the list) that starts at $at
    my ($d, $at) = @_; my ($was, @a) = pos $$d;
    pos($$d) = $at;
    while ($$d =~ /\G((?:$piece)*+)([,)}])/gc) { push @a, $1; last if $2 ne ',' }
    pos($$d) = $was;
    return @a;
}
sub calls { # every call of these functions: [name, position of its arguments, the arguments]
    my ($d, $names) = @_; my @c;
    while ($$d =~ /(?<![\w:])(?:ApexUi::)?($names)\(/g) { push @c, [$1, pos $$d] }
    push @$_, args($d, $_->[1]) for @c;
    return @c;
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
    BeginAdvanced => '-NL', CardHeader => '-NL', CardStatusHeader => '-NL--NN', GalleryHeading => '-N', PageTitle => 'NL', PageHeader => 'NL-----L',
    BreadcrumbHeader => '--NL', NavRow => '--NLL', ModalHeader => '-NLL', FeaturePageHeader => '-NL', FeatureBody => '--NL', FeatureBodyWith => '--NL',
    FeatureCard => '--NL', FeatureCardWith => '--NL', FeatureSwitchRow => '-NL', TextButton => 'NL', IconTextButton => 'N-L', IconButton => '--L',
    ActionMenuItem => 'N', LinkRow => '-N', SetNextRowBadge => 'NL', SetNextRowInfo => 'L', SetNextRowAction => '-L', IconNote => '-L',
    NoteAction => '-LN', TurnOnNote => 'L-N-L', ConfirmRow => 'LLN', ReportChange => 'L', ReportNotice => 'L', RowValue => 'N', Tooltip => 'L', MutedText => 'P',
);
my @products = ('Apex', 'Apex Launcher', 'Apex Radiance', 'DXVK', 'FXAA', 'ReShade Effect Shader Toggler', 'SMAA'); # (and the pages' names keep their capitals)
my $options = qr/tooltip|leftLabel|rightLabel|valueText|holdTooltip|titleBadge|chipTooltip/;
my $not_ours = qr/\b(per-pixel|lightmaps?|texels?|vertex|dither\w*|mipmaps?|framebuffer|depth buffers?|rigs?|\w*colour\w*|behaviour|centred?|favourites?|neighbour\w*)\b/i;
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
            $has{$key} = 1 if @to == ($f =~ /tr_/ ? 3 : 1) && !grep { $_ eq '' } @to;
            $tr{$key} //= $f if $f =~ /tr_/;
        }
        push @tables, [$f, \%has];
    }
    for my $table (@tables) {
        my ($f, $has) = @$table;
        add('language', map { "$f: \"$_\"" } grep { !$has->{$_} && ($f =~ /lang_/ || $tr{$_} eq $f) } keys %tr);
    }
    add('audit', 'i18n/lang_*.cpp: no translation was found: correct how tools/menu_audit.pl reads them') unless grep { $_->[0] =~ /lang_/ && %{$_->[1]} } @tables;
    my $proper = join '|', map { quotemeta } sort { length $b <=> length $a } (@products, need('apex_gui.cpp', 'kTiles', qr/kTiles\[\] = \{(.*?)^    \};/ms) =~ /\{"\w+", IconId::\w+, "([^"]*)"/g);
    for my $f (@pages) {
        my $d = code($f);
        my (%untranslated, %copy);
        my $look = sub {
            my ($role, $t) = @_;
            (my $shown = $t) =~ s/##.*//s;
            return if $shown !~ /[A-Za-z]/ || $shown =~ /^(?:$proper)$/;
            my $most = {N => 32, L => 90}->{$role};
            utf8::decode(my $letters = $shown);
            $untranslated{"\"$shown\""} = 1 unless $tr{$t} || $tr{$shown};
            $copy{"\"$shown\" is over $most characters"} = 1 if $most && length $letters > $most;
            $copy{"\"$shown\" ends with a period"} = 1 if $most && $shown =~ /[^.]\.$/;
            $copy{"\"$shown\" has a technical or British word, $1"} = 1 if $shown =~ $not_ours;
            $copy{"\"$shown\" is not in sentence case"} = 1 if $role eq 'N' && $shown =~ s/$proper/x/gr =~ / [A-Z][a-z]+.* [A-Z][a-z]+/;
        };
        for my $c (calls(\$d, join '|', keys %words_of)) {
            my ($fn, $at, @a) = @$c;
            my @role = split //, $words_of{$fn};
            my ($named, $line);
            for my $i (grep { $role[$_] ne '-' && defined $a[$_] } 0 .. $#role) {
                my @t = texts($a[$i]);
                @t = map { texts($_) } args(\$d, $+[0]) if $role[$i] =~ /[CD]/ && $a[$i] =~ /^\s*(\w+)\s*$/ && substr($d, 0, $at) =~ /.*\b\Q$1\E\[\w*\]\s*=\s*\{/s;
                $look->($role[$i] =~ tr/CD/NL/r, $_) for @t;
                $named //= $t[0] if $role[$i] eq 'N';
                $line //= $t[0] if $role[$i] eq 'L';
            }
            my %said = map { $_ => 1 } telling(($named // '') =~ s/##.*//r);
            $copy{"\"$line\" says its name again (\"$named\")"} = 1 if %said && telling($line // '') && !grep { !$said{$_} } telling($line);
        }
        $look->('L', $_) for map { texts($_) } $d =~ /\.(?:$options)\s*=\s*((?:$piece)*+)/g;
        counted('texts', 'untranslated', $f, 'texts without an entry in i18n/tr_*.cpp (i18n/TRANSLATING.md)', sort keys %untranslated);
        counted('copy', 'copy', $f, 'texts to reword by the copy guidelines (docs/ui.md)', sort keys %copy);
        counted('texts', 'units', $f, 'numbers whose unit nobody translates (SliderOptions::unit, or I18n::Trf)',
                grep { !/^"%[-+ 0-9.]*l*[dufgi]\s?(?:$units)"$/ } $d =~ /("%[-+ 0-9.]*l*[dufgi](?:%%)?\s?[A-Za-z][^"%]*")/g);
    }

    # 2. settings: a page of docs/ that names the source has the key, and the file's own ResetDefaults(), if it has one, puts it back
    my @docs = map { $file{$_} } grep { /^docs\/.*\.md$/ } keys %file;
    for my $f (@src) {
        my $d = code($f);
        my ($reset) = $d =~ /\bResetDefaults\(\)\s*\{(.*?)\n    \}/s;
        my ($source) = $f =~ m{([^/]+)$};
        my @its = grep { /\b\Q$source\E\b/ } @docs;
        for my $c (calls(\$d, 'Register(?:Float|Int|Bool|Enum|NamedEnum)Setting')) {
            my ($fn, $at, $var, $key) = @$c;
            next if $var =~ /\*\s*\w+$/; # (its declaration)
            ($key) = texts($key);
            if (!defined $key) { add('settings', "$f: line " . line(\$d, $at) . ": $fn: write its key as a text, for this audit to read"); next }
            add('settings', "$f: \"$key\" is not in the settings table of a page of docs/ that names $source") unless grep { /`[^`\n]*\b\Q$key\E\b[^`\n]*`/ } @its;
            my @put = ($var =~ s/[&\s]|\[.*//gr); # g.p.shape, or a part of it: g.p = Params{}
            unshift @put, $put[0] =~ s/\.\w+$//r while $put[0] =~ /\./;
            add('settings', "$f: \"$key\" ($put[-1]) is not put back by ResetDefaults()") if defined $reset && !grep { $reset =~ /(?<![\w.])\Q$_\E(?:\[\w*\])?\s*=(?!=)/ } @put;
        }
    }

    # 3. icons: no row of a card has its header's icon, no two rows share one, no row has the icon of its own button. A row's icon
    # is its own, else that of ui/row_icons.h. (Not a state's mark, and not rows of one kind that the icon's color tells apart.)
    my %row_icon = need('ui/row_icons.h', 'kRowIcons', qr/kRowIcons\[\] = \{(.*?)^\};/ms) =~ /\{($str),\s*IconId::(\w+)\}/g;
    %row_icon = map { words($_) => $row_icon{$_} } keys %row_icon;
    my $not_rows = qr/^(?:CardGroup|CardGroupToggle|GroupLabel|IconNote|NoteAction|LinkRow|MutedText|Tooltip|TextButton|IconTextButton|IconButton|ButtonWidth|ReportChange|Tr|Trf|TrLabel|SetNext\w+|PushID|OpenPopup|OpenActionMenu|ActionMenuItem|BeginAdvanced|BeginCard|GalleryHeading|NavRow|Checkbox|if|for|while|switch|return|sizeof)$/;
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
        for my $c (calls(\$d, 'SwitchRow|Slider|SliderPercent|SegmentedRow|SelectRow|BeginControlRow|ColorField|ColorRow')) {
            my ($fn, $at, @a) = @$c;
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
    my $control = qr/\bImGui::(?:Text(?:Unformatted|Wrapped|Disabled|Colored)?|(?:Small)?Button|ImageButton|Checkbox|RadioButton|(?:Begin)?Combo|(?:V?Slider|Drag|Input|Color)\w+|(?:Begin)?ListBox|Selectable|ArrowButton|TextLink\w*|TextV|TextAligned|Image(?:WithBg)?|Columns|CollapsingHeader|TreeNode\w*|BeginTab\w*|BeginTable|Separator\w*|Bullet\w*|LabelText|Spacing|NewLine|ProgressBar|MenuItem|BeginMenu\w*|SetTooltip|SetItemTooltip|BeginTooltip|PlotLines|PlotHistogram)\s*\(/;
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
        } calls(\$d, 'ImVec2|ImGui::(?:SetNextItemWidth|SameLine|SetCursorPos[XY]|Indent)|AddRect(?:Filled)?|AddCircle'));
        add('system', "$f: ImGui under another name (write ImGui:: or, better, ApexUi::)")
            if $d =~ /\busing\s+(?:namespace\s+)?(?:::)?ImGui\b|\bnamespace\s+\w+\s*=\s*(?:::)?ImGui\b|^[ \t]*#[ \t]*define\b[^\n]*\bImGui\b/m;
        while ($d =~ /(?:\b(?:Col|PushStyleColor|GetColorU32|ApexUi::\w+)|->Add\w+)\([^;{]*?\b(0x(?:[0-9A-Fa-f]{8}|[0-9A-Fa-f]{6}))\b/g) {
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
            add('lists', "$f: the description of $class does not end with \"Credits: \@loinyx\"") unless words($about // '') =~ /Credits: \@loinyx$/;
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
    [settings => 'Settings not in docs/, or not put back by ResetDefaults()'],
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
