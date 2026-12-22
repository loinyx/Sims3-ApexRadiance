#!/usr/bin/perl
# Apex Radiance menu audit (read-only). Usage: perl tools/menu_audit.pl [repo]
# Reports: menu texts without a translation entry, copy-guideline breaks (docs/ui.md "Copy guidelines"), settings keys
# missing from docs/, settings not put back by a ResetDefaults() in the same file, icons that do not tell the rows of a card
# apart, and what is drawn outside the design system. Exits with 1 on either of the last two.
use strict; use warnings;
use Cwd qw(abs_path);
use File::Basename qw(dirname);
use File::Find qw(find);
use File::Spec;

my $repo_arg = shift;
my $repo = $repo_arg // File::Spec->catdir(dirname(__FILE__), '..');
$repo = abs_path($repo) or die "no repo $repo\n";
chdir $repo or die "cannot enter repo $repo\n";
sub slurp { my $f = shift; open my $h, '<:raw', $f or return ''; local $/; my $d = <$h>; $d =~ s/\r//g; return $d; }
my @src;
find({ wanted => sub {
    return unless -f $_ && /\.(?:cpp|h)\z/;
    my $path = $File::Find::name;
    return if $path =~ m{\A\./(?:i18n|tools|outputs|work|third_party|\.claude|\.codex|Release|Public|vcpkg\w*|x64|packages)/};
    push @src, $path;
}, no_chdir => 0 }, '.');
my $lit = qr/"((?:[^"\\]|\\.)*)"/;

# 1. translation keys: the first element of every {"English", ...} entry (adjacent literals joined)
my %tr;
for my $f (glob 'i18n/tr_*.cpp') {
    my $d = slurp($f);
    while ($d =~ /\{\s*((?:"(?:[^"\\]|\\.)*"\s*(?:APEX_PRODUCT_NAME\s*)?)+),/g) {
        my $k = $1; my $s = '';
        while ($k =~ /$lit|(APEX_PRODUCT_NAME)/g) { $s .= defined $1 ? $1 : 'Apex Radiance' }
        $s =~ s/\\x([0-9A-Fa-f]{2})/chr hex $1/ge;
        $tr{$s} = 1;
    }
}

# 2. menu texts drawn by the ApexUi widgets: which argument positions carry text
my %calls = (SwitchRow => [0, 2], SliderPercent => [0, 4], SegmentedRow => [0, 1], GroupLabel => [0], TextButton => [0, 1],
             IconTextButton => [0, 2], CardHeader => [1, 2], PageTitle => [0, 1], SetNextRowBadge => [0, 1], IconNote => [1],
             Slider => [0], ReportChange => [0], NavRow => [2, 3, 4], BreadcrumbHeader => [2, 3], ActionMenuItem => [0], CardGroup => [0],
             SetNextRowInfo => [0]);
my (@missing, @copy, %seen);
sub args {
    my $s = shift; my @a; my ($depth, $cur, $inq) = (0, '', 0);
    for my $i (0 .. length($s) - 1) {
        my $ch = substr($s, $i, 1);
        if ($inq) { $cur .= $ch; $inq = 0 if $ch eq '"' && substr($s, $i - 1, 1) ne '\\'; next }
        if ($ch eq '"') { $inq = 1; $cur .= $ch; next }
        if ($ch eq ',' && !$depth) { push @a, $cur; $cur = ''; next }
        $depth++ if $ch =~ /[(\[{]/; $depth-- if $ch =~ /[)\]}]/;
        $cur .= $ch;
    }
    push @a, $cur; return @a;
}
for my $f (@src) {
    next if $f =~ m{ui/(widgets|i18n)\.cpp$};
    my $d = slurp($f);
    for my $fn (keys %calls) {
        while ($d =~ /ApexUi::$fn\(((?:[^()"]|"(?:[^"\\]|\\.)*"|\((?:[^()"]|"(?:[^"\\]|\\.)*")*\))*)\)/g) {
            my @a = args($1);
            for my $i (@{$calls{$fn}}) {
                next unless defined $a[$i] && $a[$i] =~ /^\s*$lit\s*$/;
                my $key = $1; $key =~ s/##.*//; $key =~ s/\\x([0-9A-Fa-f]{2})/chr hex $1/ge; # (\xHH escapes: the UTF-8 bytes of the tr_ entry)
                next if $key eq '' || $seen{"$f|$fn|$key"}++;
                my $isLabel = ($i == 0 && $fn =~ /^(SwitchRow|SliderPercent|SegmentedRow|Slider|TextButton|IconTextButton)$/) || ($fn eq 'CardHeader' && $i == 1);
                push @missing, "$f: $fn \"$key\"" unless $tr{$key};
                push @copy, "$f: label over 32 chars: \"$key\"" if $isLabel && length($key) > 32;
                push @copy, "$f: text over 90 chars: \"$key\"" if !$isLabel && length($key) > 90;
                push @copy, "$f: ends with a period: \"$key\"" if $key =~ /[^.]\.$/ && $key !~ /Credits: \@loinyx$/;
            }
        }
    }
    while ($d =~ /\bo\.(tooltip|leftLabel|rightLabel)\s*=\s*$lit/g) {
        my ($what, $t) = ($1, $2); next if $seen{"$f|o|$t"}++;
        push @missing, "$f: SliderOptions.$what \"$t\"" unless $tr{$t};
    }
    while ($d =~ /kTabs\[\]\s*=\s*\{([^}]*)\}/g) {
        my $l = $1; while ($l =~ /$lit/g) { push @missing, "$f: tab \"$1\"" unless $tr{$1} || $seen{"$f|tab|$1"}++ }
    }
}

# 3. settings: documented in docs/? put back by ResetDefaults()?
my (@undoc, @noreset);
my @docs;
find({ wanted => sub { push @docs, $File::Find::name if -f $_ && /\.md\z/ }, no_chdir => 0 }, 'docs');
my $docs = join "\n", map { slurp($_) } @docs;
for my $f (@src) {
    my $d = slurp($f);
    my ($reset) = $d =~ /ResetDefaults\(\)\s*\{(.*?)\n    \}/s;
    while ($d =~ /Register\w*Setting\(\s*&(\w+)\s*,\s*"(\w+)"/g) {
        my ($var, $key) = ($1, $2);
        push @undoc, "$f: $key" unless $docs =~ /\b\Q$key\E\b/;
        push @noreset, "$f: $key ($var)" if defined $reset && $reset !~ /\b\Q$var\E\b/;
    }
}

# 4. a card's icons: no row has its header's icon, no two rows share one (a row's icon: its own, else ui/row_icons.h; not a
#    state's mark, and not red, green and blue rows of one kind, which the icon's color tells apart); no row has the icon of
#    its own button; and no filter of the Color page has the icon of its family's heading
my %row_icon;
my $row_table = slurp('ui/row_icons.h');
$row_icon{$1} = $2 while $row_table =~ /\{"((?:[^"\\]|\\.)*)",\s*IconId::(\w+)\}/g;
my @icons;
my $not_rows = qr/^(?:CardGroup|CardGroupToggle|GroupLabel|IconNote|NoteAction|LinkRow|MutedText|Tooltip|TextButton|IconTextButton|IconButton|ButtonWidth|ReportChange|Tr|Trf|TrLabel|SetNext\w+|PushID|OpenPopup|OpenActionMenu|ActionMenuItem|BeginAdvanced|BeginCard|GalleryHeading|NavRow|Checkbox|if|for|while|switch|return|sizeof)$/;
for my $f (@src) {
    next if $f =~ m{ui/widgets\.cpp$};
    my $d = slurp($f);
    $d =~ s{(?<![:"])//[^\n]*}{}g;
    my ($card, $head, %by) = ('', '');
    my $next = sub { ($card, $head) = @_; %by = () };
    # a card ends at EndCard, at the next header, at another tab's case and at the function's end
    while ($d =~ /\b(EndCard)\(|^(\}|    \})|\b(case\s+\w+|default)\s*:|\b(\w+)\(/mg) {
        if (!defined $4) { $next->('', ''); next }
        my ($fn, $from) = ($4, pos $d);
        next if $fn =~ $not_rows;
        my ($depth, $quoted, $to) = (1, 0, $from);
        for (; $depth && $to < length $d && $to < $from + 700; $to++) { # the call's own arguments, up to a lambda's body
            my $ch = substr($d, $to, 1);
            if ($quoted) { if ($ch eq '\\') { $to++ } elsif ($ch eq '"') { $quoted = 0 } next }
            if ($ch eq '"') { $quoted = 1 } elsif ($ch eq '(') { $depth++ } elsif ($ch eq ')') { $depth-- } elsif ($ch eq '{') { last }
        }
        my $call = substr($d, $from, $to - $from);
        if ($fn =~ /^(?:Card(?:Status)?Header|CardTop|card)$/) {
            next unless $call =~ /^[^,]*(?:,\s*)?(?:ApexUi::)?IconId::(\w+),\s*(?:\w+\s*\?\s*)?$lit/;
            $next->($2, $1);
            next;
        }
        next unless $call =~ /^\s*(?:[\w:]+\s*,\s*)?$lit/; # (the label is first, or second after the feature's name)
        my $label = $1; $label =~ s/##.*//;
        $label = $2 if !$row_icon{$label} && $call =~ /^\s*$lit\s*,\s*$lit/; # (a style row: its key, then its label)
        next unless $row_icon{$label};
        my $icon = $call =~ /IconId::(\w+)/ ? $1 : $row_icon{$label};
        next if $icon =~ /^(?:None|CircleCheck)$/;
        push @icons, "$f: \"$label\" has its card's icon, $icon (\"$card\")" if $icon eq $head;
        (my $kind = $label) =~ s/^(?:Red|Green|Blue) (?=dye|curve)//;
        push @icons, "$f: \"$label\" and \"$by{$icon}\" share $icon" . ($card ? " (\"$card\")" : '') if defined $by{$icon} && $by{$icon} !~ /^(?:(?:Red|Green|Blue) )?\Q$kind\E$/;
        $by{$icon} //= $label;
    }
}

for my $f (@src) {
    my $d = slurp($f);
    while ($d =~ /\bBeginControlRow\($lit(.*?)\bEndControlRow\(/sg) {
        my ($label, $body) = ($1, $2);
        my $icon = $body =~ /^[^;{]*IconId::(\w+)\)/ ? $1 : $row_icon{$label} // next;
        while ($body =~ /\bIconTextButton\($lit,\s*(?:ApexUi::)?IconId::(\w+)/g) {
            push @icons, "$f: \"$label\" has the icon of its button \"$1\", $2" if $2 eq $icon && $1 !~ /^##/;
        }
    }
}

{
    my $d = slurp('features/picture.cpp');
    my @heads = ($d =~ /kFamilyIcons\[\]\s*=\s*\{([^}]*)\}/)[0] =~ /IconId::(\w+)/g;
    my %family;
    $family{$1} = $2 while $d =~ /\{"([^"]+)", &q\.\w+, (\d)\}/g;
    while ($d =~ /\bcard\("\w+", IconId::(\w+), "([^"]+)"/g) {
        push @icons, "features/picture.cpp: \"$2\" has its heading's icon, $1" if defined $family{$2} && $heads[$family{$2}] eq $1;
    }
}

# 6. the design system (docs/ui.md "Keeping the design"): pages are made of ApexUi's widgets and VioletTheme's colors. What a file
# still draws by hand (developer tools, mostly) is counted here: the counts only go down, and a file that is not listed has none.
my %raw_controls = (
    'features/frame_profiler.cpp' => 102, 'patches/night_terrain_relight_patch.cpp' => 43, 'apex_gui.cpp' => 40,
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
);
my %own_colors = (
    'features/picture.cpp' => 6, 'features/resource_cache.cpp' => 2, 'features/screen_control.cpp' => 2,
    'features/sky_light.cpp' => 2, 'apex_gui.cpp' => 1, 'features/fast_cas.cpp' => 1, 'features/fast_dxt.cpp' => 1,
    'features/fast_refpack.cpp' => 1, 'features/frame_profiler.cpp' => 1, 'features/object_index.cpp' => 1,
    'patches/looks_patch.cpp' => 1,
); # (the color mixer's hues, a screenshot's overlay and what the developer tools mark)
my $control = qr/\bImGui::(?:Text(?:Unformatted|Wrapped|Disabled|Colored)?|(?:Small)?Button|ImageButton|Checkbox|RadioButton|(?:Begin)?Combo|(?:V?Slider|Drag|Input|Color)\w+|(?:Begin)?ListBox|Selectable|CollapsingHeader|TreeNode\w*|BeginTab\w*|BeginTable|Separator\w*|Bullet\w*|LabelText|Spacing|NewLine|ProgressBar|MenuItem|BeginMenu\w*|SetTooltip|SetItemTooltip|BeginTooltip|PlotLines|PlotHistogram)\s*\(/;
my $color = qr/\bIM_COL32\w*\(|\bIm(?:Vec4|Color)\(\s*[\d.]+f?\s*(?:,\s*[\d.]+f?\s*){2,3}\)/;
my @system;
for my $f (@src) {
    next if $f =~ m{^\./ui/};
    (my $name = $f) =~ s{^\./}{};
    my $d = slurp($f);
    $d =~ s{(?<![:"])//[^\n]*}{}g;
    for (['raw ImGui controls (use ApexUi::, ui/widgets.h)', $control, \%raw_controls, 'raw_controls'],
         ['colors of its own (use VioletTheme::k*)', $color, \%own_colors, 'own_colors']) {
        my ($what, $pattern, $allowed, $table) = @$_;
        my @lines;
        push @lines, 1 + (substr($d, 0, $-[0]) =~ tr/\n//) while $d =~ /$pattern/g;
        my $known = $allowed->{$name} // 0;
        push @system, "$name: " . @lines . " $what, $known allowed: lines " . join(', ', @lines) if @lines > $known;
        push @system, "$name: only " . @lines . " $what left: lower its count in tools/menu_audit.pl, \%$table" if @lines < $known;
    }
    while ($d =~ /\bApexUi::(SwitchRow|SliderPercent|SegmentedRow|SelectRow|BeginControlRow)\(\s*$lit([^;{]*)/g) {
        my ($call, $label) = ($3, $2);
        $label =~ s/##.*//;
        push @system, "$name: \"$label\" has no icon: add it to ui/row_icons.h, or pass IconId::None where no row of the card has one"
            if $label ne '' && !$row_icon{$label} && $call !~ /IconId::/;
    }
}

sub section { my ($t, @l) = @_; printf "== %s: %d\n", $t, scalar @l; print "   $_\n" for sort @l; }
section('Menu texts without a translation entry (i18n/tr_*.cpp)', @missing);
section('Copy guideline breaks (docs/ui.md "Copy guidelines")', @copy);
section('Settings keys not in docs/ (add them to the feature doc settings table)', @undoc);
section('Settings not put back by ResetDefaults() in their file', @noreset);
section('Icons a card repeats (ui/row_icons.h)', @icons);
section('Outside the design system (docs/ui.md "Keeping the design")', @system);
print "(Texts built at run time, Trf formats and raw ImGui text are not seen here: check Developer > Language in game.)\n";
exit(@icons || @system ? 1 : 0);
