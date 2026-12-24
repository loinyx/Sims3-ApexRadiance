#pragma once
// What's new: the short player-facing changelog on the menu's What's new page (the sidebar, or the version at the
// bottom of the menu).
// The release process (docs/release-process.md) adds the new version at the top of apex_changelog.cpp,
// written from docs/releases/<version>.md, and adds the lines to i18n/tr_menu.cpp. Newest first.

namespace ApexChangelog {

struct Release {
    const char* version;          // "2.6.0"
    const char* date;             // "2026-10-05"; empty while unreleased
    const char* const* added;     // nullptr-terminated English lines (translated with I18n::Tr when drawn)
    const char* const* improved;
    const char* const* fixed;
    // (optional) one sentence on what the player will notice; the version picker's line of a series without seriesHeadline
    const char* headline = nullptr;
    const char* const* highlights = nullptr; // short titles, nullptr-terminated: the rows at the top of the newest series
    // (optional) one per highlight: the setting its row opens, "<page>|<row label>" (page = a menu tour stop name,
    // "shadows", "lighting-fixes"; the row's English label), "" = none. The newest series' x.y.0 rows also get a "New"
    // chip and their sidebar page a dot until their page and tab are opened
    const char* const* targets = nullptr;
    // (optional) one muted line under each highlight's title
    const char* const* highlightLines = nullptr;
    // (optional, an x.y.0) the series' line in the version picker; else its headline
    const char* seriesHeadline = nullptr;
    // (an x.y.0) the page opens with the featured Atmosphere card above its highlights
    bool featured = false;
    // (optional) one icon name (ApexUi::IconName) per highlight ("sun"), drawn before its title
    const char* const* highlightIcons = nullptr;
};

int Count();
const Release& Get(int index); // 0 = the newest

} // namespace ApexChangelog
