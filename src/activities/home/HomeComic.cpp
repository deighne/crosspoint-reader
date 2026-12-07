// Comic-book home: two pages of direct-launch panels (see UI theme "Comic").
// Geometry follows docs/x4c-device-model.md.
//
//  Page 0:  [ most recent book ][ most recent non-book ]   <- physical Side L (BTN_UP) / Side R (BTN_DOWN)
//           [Library][OPDS][Transfer][More >]              <- physical front buttons 1..4
//  Page 1:  [ Sync progress   ][ Fetch today's paper   ]   <- physical Side L (BTN_UP) / Side R (BTN_DOWN)
//           [Files][Plugins][Settings][< Back]             <- physical front buttons 1..4
#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <KOReaderCredentialStore.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>

#include "CrossPointPosition.h"
#include "CrossPointSettings.h"
#include "HomeActivity.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "ProgressMapper.h"
#include "QuickFetchPaperActivity.h"
#include "activities/ActivityManager.h"
#include "activities/reader/KOReaderSyncActivity.h"
#include "components/UITheme.h"
#include "components/icons/headerIcons.h"
#include "components/icons/listIcons.h"
#include "components/icons/opdsIcons.h"
#include "fontIds.h"
#include "util/BookProgress.h"

namespace {
constexpr int HEADER_H = 38;
// The top bezel lip covers roughly the first 6 pixel rows of the panel (measured from on-device feedback),
// so header contents are centered in the visible rows 6..37 rather than 0..37.
constexpr int BEZEL_HIDDEN_TOP = 6;
constexpr int HEADER_VIS_H = HEADER_H - BEZEL_HIDDEN_TOP;
constexpr int DOCK_H = 154;
constexpr int SPLASH_TOP = HEADER_H;
constexpr int SPLASH_BOTTOM = 800 - DOCK_H;           // 646
constexpr int SPLASH_H = SPLASH_BOTTOM - SPLASH_TOP;  // 608
constexpr int COVER_THUMB_H = 608;

int activeComicThumbH() { return COVER_THUMB_H; }

// Crisp vertical center ink gutter (eliminates diagonal 1-bit stair-stepping).
constexpr int GUTTER_W = 6;
constexpr int LEFT_PANE_W = (480 - GUTTER_W) / 2;   // 237
constexpr int GUTTER_X = LEFT_PANE_W;               // 237..243
constexpr int RIGHT_PANE_X = GUTTER_X + GUTTER_W;   // 243
constexpr int RIGHT_PANE_W = 480 - RIGHT_PANE_X;    // 237

// Empirically calibrated X4 Classic side page-turn paddles: y = 180..308 (128px full button span).
constexpr int SIDE_FLAG_Y = 180;
constexpr int SIDE_FLAG_H = 128;
constexpr int SIDE_FLAG_W = 24;

// Exact vertical centering using actual glyph cap-height metrics (ascender - glyph->top, glyph->height).
int centeredTextY(const GfxRenderer& r, int fontId, int boxY, int boxH,
                  EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  const int asc = r.getFontAscenderSize(fontId);
  const auto it = r.getFontMap().find(fontId);
  if (it != r.getFontMap().end()) {
    if (const auto* g = it->second.getGlyph('H', style)) {
      const int inkTopOffset = asc - static_cast<int>(g->top);
      return boxY + (boxH - static_cast<int>(g->height)) / 2 - inkTopOffset;
    }
  }
  return boxY + (boxH - r.getLineHeight(fontId)) / 2;
}

std::string formatHeaderDate() {
  struct tm t {};
  if (!halClock.isAvailable() || !halClock.localTime(t) || t.tm_year < 120) {
    return "CROSSPOINT";
  }
  static constexpr const char* DAYS[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  static constexpr const char* MONTHS[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                             "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
  const char* wd = (t.tm_wday >= 0 && t.tm_wday < 7) ? DAYS[t.tm_wday] : "";
  const char* mo = (t.tm_mon >= 0 && t.tm_mon < 12) ? MONTHS[t.tm_mon] : "";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%s, %s %d", wd, mo, t.tm_mday);
  return std::string(buf);
}

std::string formatSyncServerLabel() {
  std::string url = KOREADER_STORE.getServerUrl();
  if (url.empty()) return "sync.crosspointreader.com";
  if (url.rfind("https://", 0) == 0) {
    url.erase(0, 8);
  } else if (url.rfind("http://", 0) == 0) {
    url.erase(0, 7);
  }
  while (!url.empty() && url.back() == '/') url.pop_back();
  return url;
}

bool containsCI(const std::string& haystack, const char* needle) {
  const size_t nLen = std::strlen(needle);
  if (nLen == 0 || haystack.size() < nLen) return false;
  for (size_t i = 0; i + nLen <= haystack.size(); ++i) {
    bool ok = true;
    for (size_t j = 0; j < nLen; ++j) {
      if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
          std::tolower(static_cast<unsigned char>(needle[j]))) {
        ok = false;
        break;
      }
    }
    if (ok) return true;
  }
  return false;
}

bool isNonBookEntry(const RecentBook& b) {
  if (b.path.rfind("/Wikipedia/", 0) == 0) return true;
  if (FsHelpers::hasTxtExtension(b.path) || FsHelpers::hasMarkdownExtension(b.path)) return true;
  if (containsCI(b.path, "crosspaper") || containsCI(b.title, "crosspaper") || containsCI(b.path, "newspaper") ||
      containsCI(b.title, "newspaper") || containsCI(b.path, "wikipedia") || containsCI(b.title, "the verge")) {
    return true;
  }
  return false;
}

// Draw a non-rotated row-major freeink::Icon (bit 0 = ink, bit 1 = transparent).
void drawFreeInkIcon(const GfxRenderer& r, const freeink::Icon& icon, int x, int y, bool black = true) {
  const int rowBytes = (icon.w + 7) / 8;
  for (int row = 0; row < icon.h; ++row) {
    for (int col = 0; col < icon.w; ++col) {
      const uint8_t byte = icon.bits[row * rowBytes + (col >> 3)];
      const bool isInk = ((byte >> (7 - (col & 7))) & 1) == 0;
      if (isInk) {
        r.drawPixel(x + col, y + row, black);
      }
    }
  }
}

void centerText(const GfxRenderer& r, int fontId, int cx, int y, const char* text, bool black,
                EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  const int tw = r.getTextWidth(fontId, text, style);
  r.drawText(fontId, cx - tw / 2, y, text, black, style);
}

// Hard-shadow comic caption/label box.
void comicBox(const GfxRenderer& r, int x, int y, int w, int h, int shadow = 4) {
  if (shadow > 0) {
    r.fillRect(x + shadow, y + shadow, w, h, true);
  }
  r.fillRect(x, y, w, h, false);
  r.drawRect(x, y, w, h, 3, true);
}

// Fill coarse Ben-Day halftone dots inside a rectangular panel.
void fillBenDayRect(const GfxRenderer& r, int x0, int y0, int w, int h, int spacing = 6) {
  const int x1 = x0 + w;
  const int y1 = y0 + h;
  for (int y = y0; y < y1; ++y) {
    if ((y % spacing) != 0) continue;
    for (int x = x0; x < x1; ++x) {
      if ((x % spacing) == 0) {
        r.drawPixel(x, y, true);
        if (x + 1 < x1 && y + 1 < y1) {
          r.drawPixel(x + 1, y, true);
          r.drawPixel(x, y + 1, true);
        }
      }
    }
  }
}

// Full-span side-button callout tab matching the physical X4 Classic paddles (y = 180..308, height 128px).
void drawSideButtonFlag(const GfxRenderer& r, bool leftSide, const char* label) {
  const int fx = leftSide ? 0 : (480 - SIDE_FLAG_W);
  const int fy = SIDE_FLAG_Y;

  if (leftSide) {
    r.fillRect(fx + 3, fy + 3, SIDE_FLAG_W, SIDE_FLAG_H, true);
  } else {
    r.fillRect(fx - 3, fy + 3, SIDE_FLAG_W, SIDE_FLAG_H, true);
  }
  r.fillRect(fx, fy, SIDE_FLAG_W, SIDE_FLAG_H, true);

  // Crisp 2px white inner border on exposed 3 sides
  r.fillRect(fx, fy, SIDE_FLAG_W, 2, false);
  r.fillRect(fx, fy + SIDE_FLAG_H - 2, SIDE_FLAG_W, 2, false);
  if (leftSide) {
    r.fillRect(fx + SIDE_FLAG_W - 2, fy, 2, SIDE_FLAG_H, false);
  } else {
    r.fillRect(fx, fy, 2, SIDE_FLAG_H, false);
  }

  // Center the [arrow + gap + rotated text] group vertically inside the 128px paddle height!
  const int tw = r.getTextWidth(SMALL_FONT_ID, label, EpdFontFamily::REGULAR);
  const int th = r.getTextHeight(SMALL_FONT_ID);
  constexpr int arrowH = 10;
  constexpr int gap = 10;
  const int groupH = arrowH + gap + tw;
  const int groupTop = fy + (SIDE_FLAG_H - groupH) / 2;

  if (leftSide) {
    const int xs[3] = {fx + 6, fx + 16, fx + 16};
    const int ys[3] = {groupTop + 5, groupTop, groupTop + 10};
    r.fillPolygon(xs, ys, 3, false);
  } else {
    const int xs[3] = {fx + 18, fx + 8, fx + 8};
    const int ys[3] = {groupTop + 5, groupTop, groupTop + 10};
    r.fillPolygon(xs, ys, 3, false);
  }

  const int tx = fx + (SIDE_FLAG_W - th) / 2 - 1;
  const int ty = groupTop + arrowH + gap + tw;
  r.drawTextRotated90CW(SMALL_FONT_ID, tx, ty, label, false, EpdFontFamily::REGULAR);
}

void drawCornerTag(const GfxRenderer& r, bool leftSide, const char* text) {
  const int tw = r.getTextWidth(SMALL_FONT_ID, text, EpdFontFamily::REGULAR);
  const int boxW = tw + 22;
  constexpr int boxH = 30;
  const int x = leftSide ? 0 : (480 - boxW);
  const int y = SPLASH_TOP;
  r.fillRect(leftSide ? (x + 3) : (x - 3), y + 3, boxW, boxH, true);
  r.fillRect(x, y, boxW, boxH, false);
  r.drawRect(x, y, boxW, boxH, 2, true);
  r.drawText(SMALL_FONT_ID, x + 11, centeredTextY(r, SMALL_FONT_ID, y, boxH), text, true, EpdFontFamily::REGULAR);
}

void drawNewspaperSplashArt(const GfxRenderer& r, const RecentBook& paper) {
  fillBenDayRect(r, RIGHT_PANE_X, SPLASH_TOP, RIGHT_PANE_W, SPLASH_H, 6);

  // 1. Masthead Banner (x=253..447 -> clears both vertical gutter and right side-button flag!)
  const int mx = RIGHT_PANE_X + 10;  // 253
  const int my = SPLASH_TOP + 46;    // 84..170 (ends cleanly above SIDE_FLAG_Y=180!)
  const int mw = 212;
  const int mh = 86;
  comicBox(r, mx, my, mw, mh, 4);
  r.drawText(SMALL_FONT_ID, mx + 12, my + 10, "DAILY RSS DIGEST", true, EpdFontFamily::REGULAR);
  r.fillRect(mx + 12, my + 34, mw - 24, 2, true);
  const std::string mast = isNonBookEntry(paper) ? "CrossPaper" : paper.title;
  const std::string mastTrunc = r.truncatedText(UI_12_FONT_ID, mast.c_str(), mw - 24, EpdFontFamily::BOLD);
  r.drawText(UI_12_FONT_ID, mx + 12, my + 44, mastTrunc.c_str(), true, EpdFontFamily::BOLD);

  // 2. Front-Page Dispatch Sheet (x=253..447 -> width 194px, clears the right READ flag at x=456..480!)
  const int sx = RIGHT_PANE_X + 10;
  const int sy = my + mh + 20;  // 190
  const int sw = 194;
  const int sh = 318;           // 190..508
  comicBox(r, sx, sy, sw, sh, 4);

  const char* pill = containsCI(paper.path, "wiki") ? "WIKIPEDIA" : "THE VERGE";
  const int pw = r.getTextWidth(SMALL_FONT_ID, pill) + 14;
  constexpr int pillH = 24;
  r.fillRect(sx + 12, sy + 14, pw, pillH, true);
  r.drawText(SMALL_FONT_ID, sx + 19, centeredTextY(r, SMALL_FONT_ID, sy + 14, pillH), pill, false);

  const auto headLines = r.wrappedText(UI_10_FONT_ID, paper.title.c_str(), sw - 24, 3, EpdFontFamily::BOLD);
  int ty = sy + 50;
  for (const auto& ln : headLines) {
    r.drawText(UI_10_FONT_ID, sx + 12, ty, ln.c_str(), true, EpdFontFamily::BOLD);
    ty += 28;
  }

  ty += 8;
  r.fillRect(sx + 12, ty, sw - 24, 2, true);
  ty += 14;

  const char* summary = containsCI(paper.path, "wiki")
                            ? "Saved offline article ready to read."
                            : "Full-text subscriber articles bundled for offline reading.";
  const auto bodyLines = r.wrappedText(SMALL_FONT_ID, summary, sw - 24, 4, EpdFontFamily::REGULAR);
  for (const auto& ln : bodyLines) {
    if (ty + 22 > sy + sh - 12) break;
    r.drawText(SMALL_FONT_ID, sx + 12, ty, ln.c_str(), true, EpdFontFamily::REGULAR);
    ty += 23;
  }
}
}  // namespace

int HomeActivity::comicBookIdx() const {
  for (size_t i = 0; i < recentBooks.size(); ++i) {
    if (!isNonBookEntry(recentBooks[i])) return static_cast<int>(i);
  }
  return recentBooks.empty() ? -1 : 0;
}

int HomeActivity::comicPaperIdx() const {
  const int bookIdx = comicBookIdx();
  for (size_t i = 0; i < recentBooks.size(); ++i) {
    if (static_cast<int>(i) != bookIdx && isNonBookEntry(recentBooks[i])) {
      return static_cast<int>(i);
    }
  }
  for (size_t i = 0; i < recentBooks.size(); ++i) {
    if (static_cast<int>(i) != bookIdx) return static_cast<int>(i);
  }
  return -1;
}

void HomeActivity::comicLoadCovers() {
  recentsLoading = true;
  const int thumbH = activeComicThumbH();
  const int indices[2] = {comicBookIdx(), comicPaperIdx()};
  bool showingLoading = false;
  Rect popupRect;
  for (const int idx : indices) {
    if (idx < 0) continue;
    RecentBook& book = recentBooks[idx];
    if (book.coverBmpPath.empty() && FsHelpers::hasReflowableBookExtension(book.path)) {
      auto epubProbe = makeUniqueNoThrow<Epub>(book.path, "/.crosspoint");
      if (epubProbe) book.coverBmpPath = epubProbe->getThumbBmpPath();
    }
    if (book.coverBmpPath.empty()) continue;
    if (Storage.exists(UITheme::getCoverThumbPath(book.coverBmpPath, thumbH).c_str())) continue;
    if (!FsHelpers::hasReflowableBookExtension(book.path)) continue;
    if (!showingLoading) {
      showingLoading = true;
      popupRect = GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
      GUI.fillPopupProgress(renderer, popupRect, 15);
    }
    auto epub = makeUniqueNoThrow<Epub>(book.path, "/.crosspoint");
    if (!epub) {
      LOG_ERR("HOME", "OOM: comic cover epub");
      continue;
    }
    epub->load(false, true);
    if (!epub->generateThumbBmp(thumbH)) {
      book.coverBmpPath.clear();
    }
  }
  recentsLoaded = true;
  recentsLoading = false;
}

void HomeActivity::drawComicCover(int x, int y, int w, int h, const RecentBook& book, const int thumbH) {
  bool drawn = false;
  if (!book.coverBmpPath.empty()) {
    const std::string path = UITheme::getCoverThumbPath(book.coverBmpPath, thumbH);
    HalFile file;
    if (Storage.openFileForRead("HOME", path, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok) {
        const bool prevDither = renderer.imagesDitheredInBw();
        renderer.setDitherImagesInBw(true);
        drawn = BaseTheme::drawCoverThumbFill(renderer, bitmap, Rect{x, y, w, h});
        renderer.setDitherImagesInBw(prevDither);
      }
    }
  }
  if (!drawn) {
    renderer.fillRectDither(x, y, w, h, Color::LightGray);
    const int boxW = w - 48;
    const auto lines = renderer.wrappedText(UI_12_FONT_ID, book.title.c_str(), boxW - 24, 4, EpdFontFamily::BOLD);
    const int lh = 32;
    const int blockH = static_cast<int>(lines.size()) * lh + 28;
    const int bx = x + 28;
    const int by = y + (h - blockH) / 2 - 30;
    comicBox(renderer, bx, by, boxW, blockH, 4);
    int ty = by + 14;
    for (const auto& line : lines) {
      centerText(renderer, UI_12_FONT_ID, bx + boxW / 2, ty, line.c_str(), true, EpdFontFamily::BOLD);
      ty += lh;
    }
  }
}

void HomeActivity::drawComicCaption(int x, int y, int w, const RecentBook& book) {
  constexpr int boxH = 104;
  comicBox(renderer, x, y, w, boxH, 4);
  const int innerW = w - 22;

  const std::string title = renderer.truncatedText(UI_10_FONT_ID, book.title.c_str(), innerW, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, x + 11, y + 9, title.c_str(), true, EpdFontFamily::BOLD);

  const std::string rawSub = book.author.empty() ? std::string("Ready to read") : book.author;
  const std::string sub = renderer.truncatedText(SMALL_FONT_ID, rawSub.c_str(), innerW);
  renderer.drawText(SMALL_FONT_ID, x + 11, y + 40, sub.c_str(), true);

  const int pct = loadBookProgress(book.path);
  const int barY = y + 73;
  constexpr int barH = 12;
  const std::string pctText = pct >= 0 ? (std::to_string(pct) + "%") : std::string("NEW");
  const int pctW = renderer.getTextWidth(SMALL_FONT_ID, pctText.c_str()) + 8;
  const int barW = std::max(40, innerW - pctW);
  renderer.drawRect(x + 11, barY, barW, barH, 2, true);
  if (pct > 0) {
    renderer.fillRect(x + 13, barY + 2, std::max(2, ((barW - 4) * std::min(pct, 100)) / 100), barH - 4, true);
  }
  renderer.drawText(SMALL_FONT_ID, x + 11 + barW + 8, centeredTextY(renderer, SMALL_FONT_ID, barY, barH),
                    pctText.c_str(), true);
}

void HomeActivity::drawComicDock(const char* const* labels, const uint8_t* const* /*unused*/, const int count) {
  const int w = renderer.getScreenWidth();
  const int y0 = renderer.getScreenHeight() - DOCK_H;
  renderer.fillRect(0, y0, w, DOCK_H, true);

  const freeink::Icon* page0Icons[4] = {&icon_library_32, &icon_radio_tower_32, &icon_wifi_32, &icon_page_next_32};
  const freeink::Icon* page1Icons[4] = {&icon_folder_32, &icon_blocks_32, &icon_settings_32, &icon_header_back_32};
  const freeink::Icon* const* icons = (comicPage == 0) ? page0Icons : page1Icons;

  const int cellW = (w - (count - 1) * 4) / count;
  for (int i = 0; i < count; ++i) {
    const int x = i * (cellW + 4);
    const bool invert = (i == count - 1);
    const int cy = y0 + 4;
    const int ch = DOCK_H - 4;

    constexpr int bannerH = 32;
    const int by = cy + 78;
    const int lw = renderer.getTextWidth(SMALL_FONT_ID, labels[i]);
    const int bw = std::min(cellW - 14, lw + 18);
    const int bx = x + (cellW - bw) / 2;
    const int labelTextY = centeredTextY(renderer, SMALL_FONT_ID, by, bannerH);

    if (!invert) {
      renderer.fillRect(x, cy, cellW, ch, false);
      for (int hy = cy + 4; hy < cy + ch - 4; hy += 7) {
        for (int hx = x + 4; hx < x + cellW - 4; hx += 7) {
          renderer.drawPixel(hx, hy, true);
        }
      }
      if (icons[i]) {
        drawFreeInkIcon(renderer, *icons[i], x + (cellW - 32) / 2, cy + 28, true);
      }
      comicBox(renderer, bx, by, bw, bannerH, 3);
      centerText(renderer, SMALL_FONT_ID, x + cellW / 2, labelTextY, labels[i], true);
    } else {
      renderer.fillRect(x, cy, cellW, ch, true);
      for (int hy = cy + 5; hy < cy + ch - 4; hy += 7) {
        for (int hx = x + 5; hx < x + cellW - 4; hx += 7) {
          renderer.drawPixel(hx, hy, false);
        }
      }
      if (icons[i]) {
        drawFreeInkIcon(renderer, *icons[i], x + (cellW - 32) / 2, cy + 28, false);
      }
      renderer.fillRect(bx, by, bw, bannerH, false);
      centerText(renderer, SMALL_FONT_ID, x + cellW / 2, labelTextY, labels[i], true);
    }

    constexpr int numBox = 22;
    renderer.fillRect(x, cy, numBox, numBox, !invert);
    const std::string num = std::to_string(i + 1);
    centerText(renderer, SMALL_FONT_ID, x + numBox / 2, centeredTextY(renderer, SMALL_FONT_ID, cy, numBox), num.c_str(),
               invert);
  }
}

void HomeActivity::renderComic() {
  if (SETTINGS.homeOrientation == 1 || SETTINGS.homeOrientation == 2) {
    renderComicLandscape(SETTINGS.homeOrientation == 2);
    return;
  }
  const auto prevOrient = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);

  const int w = renderer.getScreenWidth();
  renderer.clearScreen();

  // 1. Top Black Ink Bar (y = 0..38) — Date on left, PG + Battery on right, all glyph-optically centered!
  renderer.fillRect(0, 0, w, HEADER_H, true);
  const int headerTextY = centeredTextY(renderer, SMALL_FONT_ID, BEZEL_HIDDEN_TOP, HEADER_VIS_H);
  const std::string leftHeader = comicPage == 0 ? formatHeaderDate() : std::string("MORE OPTIONS");
  renderer.drawText(SMALL_FONT_ID, 12, headerTextY, leftHeader.c_str(), false);

  const std::string pgStr = comicPage == 0 ? "PG 1/2" : "PG 2/2";
  const std::string battStr =
      (gpio.isUsbConnected() ? std::string("+") : std::string("")) + std::to_string(powerManager.getBatteryPercentage()) + "%";
  const int battW = renderer.getTextWidth(SMALL_FONT_ID, battStr.c_str()) + 14;
  constexpr int battH = 22;
  const int battX = w - battW - 10;
  const int battY = BEZEL_HIDDEN_TOP + (HEADER_VIS_H - battH) / 2;  // centered in visible rows 6..37 => y=11..32
  renderer.fillRect(battX, battY, battW, battH, false);
  renderer.drawText(SMALL_FONT_ID, battX + 7, centeredTextY(renderer, SMALL_FONT_ID, battY, battH), battStr.c_str(),
                    true);

  const int pgW = renderer.getTextWidth(SMALL_FONT_ID, pgStr.c_str());
  renderer.drawText(SMALL_FONT_ID, battX - pgW - 12, headerTextY, pgStr.c_str(), false);

  // 2. Upper 2-Panel Splash (y = 38..646) with crisp 6px vertical center ink gutter
  if (comicPage == 0) {
    const int bi = comicBookIdx();
    const int pi = comicPaperIdx();

    if (bi >= 0) {
      drawComicCover(0, SPLASH_TOP, LEFT_PANE_W, SPLASH_H, recentBooks[bi]);
    } else {
      fillBenDayRect(renderer, 0, SPLASH_TOP, LEFT_PANE_W, SPLASH_H, 7);
      comicBox(renderer, 30, SPLASH_TOP + 210, 184, 84, 4);
      centerText(renderer, UI_10_FONT_ID, 122, centeredTextY(renderer, UI_10_FONT_ID, SPLASH_TOP + 210, 84, EpdFontFamily::BOLD),
                 "OPEN LIBRARY", true, EpdFontFamily::BOLD);
    }

    bool rightHasBmp = false;
    if (pi >= 0 && !recentBooks[pi].coverBmpPath.empty()) {
      const std::string rPath = UITheme::getCoverThumbPath(recentBooks[pi].coverBmpPath, COVER_THUMB_H);
      rightHasBmp = Storage.exists(rPath.c_str());
    }

    if (pi >= 0 && rightHasBmp) {
      drawComicCover(RIGHT_PANE_X, SPLASH_TOP, RIGHT_PANE_W, SPLASH_H, recentBooks[pi]);
    } else if (pi >= 0) {
      drawNewspaperSplashArt(renderer, recentBooks[pi]);
    } else {
      fillBenDayRect(renderer, RIGHT_PANE_X, SPLASH_TOP, RIGHT_PANE_W, SPLASH_H, 6);
      comicBox(renderer, RIGHT_PANE_X + 16, SPLASH_TOP + 210, 184, 84, 4);
      centerText(renderer, UI_10_FONT_ID, RIGHT_PANE_X + 108,
                 centeredTextY(renderer, UI_10_FONT_ID, SPLASH_TOP + 210, 84, EpdFontFamily::BOLD), "BROWSE OPDS",
                 true, EpdFontFamily::BOLD);
    }

    // Crisp 6px Vertical Center Ink Gutter (zero diagonal jaggies!)
    renderer.fillRect(GUTTER_X, SPLASH_TOP, GUTTER_W, SPLASH_H, true);

    drawCornerTag(renderer, true, "NOW READING");
    const bool rightIsPaper = (pi >= 0 && isNonBookEntry(recentBooks[pi]));
    drawCornerTag(renderer, false, rightIsPaper ? "PAPER / WIKI" : (pi >= 0 ? "UP NEXT" : "OPDS FEED"));

    if (bi >= 0) {
      drawComicCaption(10, SPLASH_BOTTOM - 116, LEFT_PANE_W - 22, recentBooks[bi]);
    }
    if (pi >= 0) {
      drawComicCaption(RIGHT_PANE_X + 10, SPLASH_BOTTOM - 116, RIGHT_PANE_W - 22, recentBooks[pi]);
    }

    drawSideButtonFlag(renderer, true, "READ");
    drawSideButtonFlag(renderer, false, "READ");

    static const char* labels[] = {"LIBRARY", "OPDS", "TRANSFER", "MORE >"};
    drawComicDock(labels, nullptr, 4);
  } else {
    fillBenDayRect(renderer, 0, SPLASH_TOP, LEFT_PANE_W, SPLASH_H, 8);
    fillBenDayRect(renderer, RIGHT_PANE_X, SPLASH_TOP, RIGHT_PANE_W, SPLASH_H, 6);
    renderer.fillRect(GUTTER_X, SPLASH_TOP, GUTTER_W, SPLASH_H, true);

    auto drawActionHero = [&](int boxX, int boxW, const freeink::Icon& icon, const char* headline, const char* blurb,
                              int capX, int capW, const char* capTitle, const std::string& capSub) {
      const int cx = boxX + boxW / 2;
      const int cy = SPLASH_TOP + 150;
      renderer.fillRoundedRect(cx - 44 + 4, cy - 44 + 4, 88, 88, 44, Color::Black);
      renderer.fillRoundedRect(cx - 44, cy - 44, 88, 88, 44, Color::White);
      renderer.drawRoundedRect(cx - 44, cy - 44, 88, 88, 3, 44, true);
      drawFreeInkIcon(renderer, icon, cx - 16, cy - 16, true);

      const int hw = renderer.getTextWidth(UI_10_FONT_ID, headline, EpdFontFamily::BOLD);
      constexpr int headH = 36;
      const int headY = cy + 62;
      renderer.fillRect(cx - hw / 2 - 12, headY, hw + 24, headH, true);
      renderer.drawText(UI_10_FONT_ID, cx - hw / 2, centeredTextY(renderer, UI_10_FONT_ID, headY, headH, EpdFontFamily::BOLD),
                        headline, false, EpdFontFamily::BOLD);

      comicBox(renderer, boxX, cy + 116, boxW, 136, 4);
      UITheme::drawCenteredWrappedText(renderer, Rect{boxX + 12, cy + 126, boxW - 24, 116}, SMALL_FONT_ID, blurb, 4,
                                       true, EpdFontFamily::REGULAR);

      comicBox(renderer, capX, SPLASH_BOTTOM - 92, capW, 78, 4);
      renderer.drawText(UI_10_FONT_ID, capX + 11, SPLASH_BOTTOM - 83, capTitle, true, EpdFontFamily::BOLD);
      const std::string subTrunc = renderer.truncatedText(SMALL_FONT_ID, capSub.c_str(), capW - 22);
      renderer.drawText(SMALL_FONT_ID, capX + 11, SPLASH_BOTTOM - 49, subTrunc.c_str(), true);
    };

    drawCornerTag(renderer, true, "CLOUD SYNC");
    drawCornerTag(renderer, false, "DAILY DIGEST");

    const std::string syncHost = formatSyncServerLabel();
    drawActionHero(32, 194, icon_refresh_cw_32, "SYNC NOW", "Sync reading progress & clippings over Wi-Fi",
                   10, LEFT_PANE_W - 22, "SYNC SERVER", syncHost);
    drawActionHero(RIGHT_PANE_X + 10, 194, icon_file_text_32, "FETCH PAPER",
                   "Download Today's CrossPaper & open immediately", RIGHT_PANE_X + 10, RIGHT_PANE_W - 22,
                   "CROSSPAPER", "The Verge Full Feed");

    drawSideButtonFlag(renderer, true, "SYNC");
    drawSideButtonFlag(renderer, false, "PULL");

    static const char* labels[] = {"FILES", "PLUGINS", "SETTINGS", "< BACK"};
    drawComicDock(labels, nullptr, 4);
  }

  renderer.displayBuffer(cleanInitialRefresh && !firstRenderDone ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  renderer.setOrientation(prevOrient);

  if (!firstRenderDone) {
    firstRenderDone = true;
    requestUpdate();
  } else if (!recentsLoaded && !recentsLoading) {
    comicLoadCovers();
    requestUpdate();
  }
}

void HomeActivity::renderComicLandscape(const bool cw) {
  const auto prevOrient = renderer.getOrientation();
  renderer.setOrientation(cw ? GfxRenderer::Orientation::LandscapeClockwise
                             : GfxRenderer::Orientation::LandscapeCounterClockwise);
  renderer.clearScreen();

  constexpr int HDR_H = 38;
  constexpr int DOCK_W = 134;
  constexpr int DIV_W = 4;
  constexpr int GUTTER = 6;
  const int dockX = cw ? 0 : (800 - DOCK_W);
  const int canvasX = cw ? (DOCK_W + DIV_W) : 0;
  const int canvasW = 800 - DOCK_W - DIV_W;  // 662
  constexpr int TOP_Y = HDR_H;               // 38
  constexpr int PANE_H = (480 - HDR_H - GUTTER) / 2;  // 218
  constexpr int GUTTER_Y = TOP_Y + PANE_H;            // 256
  constexpr int BOT_Y = GUTTER_Y + GUTTER;            // 262

  // 1. Full-width Black Header Bar (0..800, y = 0..38)
  renderer.fillRect(0, 0, 800, HDR_H, true);
  const int headerTextY = centeredTextY(renderer, SMALL_FONT_ID, 0, HDR_H);
  const std::string leftHeader = comicPage == 0 ? formatHeaderDate() : std::string("MORE OPTIONS");
  renderer.drawText(SMALL_FONT_ID, 16, headerTextY, leftHeader.c_str(), false);

  const std::string pgStr = comicPage == 0 ? "PG 1/2" : "PG 2/2";
  const std::string battStr =
      (gpio.isUsbConnected() ? std::string("+") : std::string("")) + std::to_string(powerManager.getBatteryPercentage()) + "%";
  const int battW = renderer.getTextWidth(SMALL_FONT_ID, battStr.c_str()) + 14;
  constexpr int battH = 22;
  const int battX = 800 - battW - 14;
  const int battY = (HDR_H - battH) / 2;
  renderer.fillRect(battX, battY, battW, battH, false);
  renderer.drawText(SMALL_FONT_ID, battX + 7, centeredTextY(renderer, SMALL_FONT_ID, battY, battH), battStr.c_str(),
                    true);
  const int pgW = renderer.getTextWidth(SMALL_FONT_ID, pgStr.c_str());
  renderer.drawText(SMALL_FONT_ID, battX - pgW - 12, headerTextY, pgStr.c_str(), false);

  // 2. Vertical Comic Dock anchored to physical 120px front-button slots (no tiny arrows)
  renderer.fillRect(cw ? 0 : (dockX - DIV_W), HDR_H, DOCK_W + DIV_W, 480 - HDR_H, true);
  struct DockBtn {
    const char* num;
    const char* lbl;
    const freeink::Icon* ic;
    bool inv;
  };
  const DockBtn p1Btns[4] = {{"4", "MORE >", &icon_page_next_32, true},
                             {"3", "TRANSFER", &icon_wifi_32, false},
                             {"2", "OPDS", &icon_radio_tower_32, false},
                             {"1", "LIBRARY", &icon_library_32, false}};
  const DockBtn p2Btns[4] = {{"4", "< BACK", &icon_header_back_32, true},
                             {"3", "SETTINGS", &icon_settings_32, false},
                             {"2", "PLUGINS", &icon_blocks_32, false},
                             {"1", "FILES", &icon_folder_32, false}};
  const DockBtn* srcBtns = (comicPage == 0) ? p1Btns : p2Btns;
  constexpr int slotTops[4] = {HDR_H, 120, 240, 360};
  constexpr int slotBots[4] = {116, 236, 356, 480};

  for (int slot = 0; slot < 4; ++slot) {
    const DockBtn& b = srcBtns[cw ? (3 - slot) : slot];
    const int cy = slotTops[slot];
    const int ch = slotBots[slot] - cy;
    renderer.fillRect(dockX, cy, DOCK_W, ch, b.inv);
    for (int hy = cy + 4; hy < cy + ch - 4; hy += 7) {
      for (int hx = dockX + 4; hx < dockX + DOCK_W - 4; hx += 7) {
        renderer.drawPixel(hx, hy, !b.inv);
      }
    }
    constexpr int numBox = 20;
    renderer.fillRect(dockX, cy, numBox, numBox, !b.inv);
    centerText(renderer, SMALL_FONT_ID, dockX + numBox / 2, centeredTextY(renderer, SMALL_FONT_ID, cy, numBox), b.num,
               b.inv);
    if (b.ic) {
      drawFreeInkIcon(renderer, *b.ic, dockX + (DOCK_W - 32) / 2, (ch >= 100) ? (cy + 16) : (cy + 4), !b.inv);
    }
    const int bw = DOCK_W - 14;
    constexpr int bh = 28;
    const int bx = dockX + 7;
    const int by = (ch >= 100) ? (cy + 64) : (cy + 40);
    if (b.inv) {
      renderer.fillRect(bx, by, bw, bh, false);
    } else {
      comicBox(renderer, bx, by, bw, bh, 3);
    }
    centerText(renderer, SMALL_FONT_ID, dockX + DOCK_W / 2, centeredTextY(renderer, SMALL_FONT_ID, by, bh), b.lbl, true);
  }

  // 3. Horizontal center ink gutter
  renderer.fillRect(canvasX, GUTTER_Y, canvasW, GUTTER, true);

  auto drawCornerTagAt = [&](int tx, int ty, const char* txt) {
    const int tw = renderer.getTextWidth(SMALL_FONT_ID, txt, EpdFontFamily::REGULAR);
    const int w = tw + 22;
    constexpr int h = 26;
    renderer.fillRect(tx + 3, ty + 3, w, h, true);
    renderer.fillRect(tx, ty, w, h, false);
    renderer.drawRect(tx, ty, w, h, 2, true);
    renderer.drawText(SMALL_FONT_ID, tx + 11, centeredTextY(renderer, SMALL_FONT_ID, ty, h), txt, true);
  };

  auto drawHorizPaddleFlag = [&](int px, int py, bool topEdge, const char* txt) {
    constexpr int pw = 128;
    constexpr int ph = 24;
    renderer.fillRect(px + 3, py + (topEdge ? 3 : -3), pw, ph, true);
    renderer.fillRect(px, py, pw, ph, true);
    renderer.fillRect(px, py, 2, ph, false);
    renderer.fillRect(px + pw - 2, py, 2, ph, false);
    renderer.fillRect(px, topEdge ? (py + ph - 2) : py, pw, 2, false);

    const int tw = renderer.getTextWidth(SMALL_FONT_ID, txt, EpdFontFamily::REGULAR);
    const int groupW = 10 + 8 + tw;
    const int gx = px + (pw - groupW) / 2;
    const int midY = py + ph / 2;
    if (topEdge) {
      const int xs[3] = {gx, gx + 10, gx + 5};
      const int ys[3] = {midY + 3, midY + 3, midY - 4};
      renderer.fillPolygon(xs, ys, 3, false);
    } else {
      const int xs[3] = {gx, gx + 10, gx + 5};
      const int ys[3] = {midY - 3, midY - 3, midY + 4};
      renderer.fillPolygon(xs, ys, 3, false);
    }
    renderer.drawText(SMALL_FONT_ID, gx + 18, centeredTextY(renderer, SMALL_FONT_ID, py, ph), txt, false);
  };

  // Physical side paddles: CCW x=180..308, CW x=492..620
  const int paddleX = cw ? 492 : 180;

  if (comicPage == 0) {
    const int bi = comicBookIdx();
    const int pi = comicPaperIdx();

    auto drawHorizEntryPane = [&](int py, bool topPane, int idx, const char* tagText, const char* emptyText) {
      if (idx >= 0) {
        const RecentBook& book = recentBooks[idx];
        bool drewCover = false;
        if (!book.coverBmpPath.empty()) {
          const std::string path = UITheme::getCoverThumbPath(book.coverBmpPath, COVER_THUMB_H);
          HalFile file;
          if (Storage.openFileForRead("HOME", path, file)) {
            Bitmap bitmap(file);
            if (bitmap.parseHeaders() == BmpReaderError::Ok) {
              const int covW = std::min(bitmap.getWidth(), canvasW);
              renderer.fillRect(canvasX, py, covW, PANE_H, false);
              if (covW < canvasW) {
                fillBenDayRect(renderer, canvasX + covW, py, canvasW - covW, PANE_H, topPane ? 6 : 7);
              }
              const int xOff = (bitmap.getWidth() < canvasW) ? -((canvasW - bitmap.getWidth()) / 2) : 0;
              const bool prevDither = renderer.imagesDitheredInBw();
              renderer.setDitherImagesInBw(true);
              drewCover = BaseTheme::drawCoverThumbFill(renderer, bitmap, Rect{canvasX, py, canvasW, PANE_H}, xOff);
              renderer.setDitherImagesInBw(prevDither);
            }
          }
        }
        if (!drewCover) {
          fillBenDayRect(renderer, canvasX, py, canvasW, PANE_H, topPane ? 6 : 7);
          comicBox(renderer, canvasX + 18, py + 42, 290, PANE_H - 64, 4);
          const auto lines = renderer.wrappedText(UI_10_FONT_ID, book.title.c_str(), 262, 3, EpdFontFamily::BOLD);
          const int lh = 26;
          int ty = py + 42 + (PANE_H - 64 - static_cast<int>(lines.size()) * lh) / 2;
          for (const auto& line : lines) {
            centerText(renderer, UI_10_FONT_ID, canvasX + 18 + 145, ty, line.c_str(), true, EpdFontFamily::BOLD);
            ty += lh;
          }
        }

        constexpr int cardW = 304;
        constexpr int cardH = 96;
        const int cardX = canvasX + canvasW - cardW - 12;
        const int cardY = py + PANE_H - (topPane ? (cardH + 12) : (cardH + 28));
        comicBox(renderer, cardX, cardY, cardW, cardH, 4);

        const int innerW = cardW - 24;
        const std::string title = renderer.truncatedText(UI_10_FONT_ID, book.title.c_str(), innerW, EpdFontFamily::BOLD);
        renderer.drawText(UI_10_FONT_ID, cardX + 12, cardY + 9, title.c_str(), true, EpdFontFamily::BOLD);
        const std::string rawSub = book.author.empty() ? std::string("Ready to read") : book.author;
        const std::string sub = renderer.truncatedText(SMALL_FONT_ID, rawSub.c_str(), innerW);
        renderer.drawText(SMALL_FONT_ID, cardX + 12, cardY + 38, sub.c_str(), true);

        const int pct = loadBookProgress(book.path);
        const int barY = cardY + cardH - 26;
        constexpr int barH = 12;
        const std::string pctText = pct >= 0 ? (std::to_string(pct) + "%") : std::string("NEW");
        const int pctW = renderer.getTextWidth(SMALL_FONT_ID, pctText.c_str()) + 10;
        const int barW = std::max(50, innerW - pctW);
        renderer.drawRect(cardX + 12, barY, barW, barH, 2, true);
        if (pct > 0) {
          renderer.fillRect(cardX + 14, barY + 2, std::max(2, ((barW - 4) * std::min(pct, 100)) / 100), barH - 4,
                            true);
        }
        renderer.drawText(SMALL_FONT_ID, cardX + 12 + barW + 8, centeredTextY(renderer, SMALL_FONT_ID, barY, barH),
                          pctText.c_str(), true);
      } else {
        fillBenDayRect(renderer, canvasX, py, canvasW, PANE_H, topPane ? 6 : 7);
        comicBox(renderer, canvasX + 40, py + 58, canvasW - 80, PANE_H - 104, 4);
        centerText(renderer, UI_10_FONT_ID, canvasX + canvasW / 2,
                   centeredTextY(renderer, UI_10_FONT_ID, py + 58, PANE_H - 104, EpdFontFamily::BOLD), emptyText, true,
                   EpdFontFamily::BOLD);
      }

      drawCornerTagAt(canvasX, py, tagText);
      drawHorizPaddleFlag(paddleX, topPane ? TOP_Y : (480 - 24), topPane, "READ");
    };

    drawHorizEntryPane(TOP_Y, true, bi, "NOW READING", "OPEN LIBRARY");
    const bool botIsPaper = (pi >= 0 && isNonBookEntry(recentBooks[pi]));
    drawHorizEntryPane(BOT_Y, false, pi, botIsPaper ? "PAPER / WIKI" : (pi >= 0 ? "UP NEXT" : "OPDS FEED"),
                       "BROWSE OPDS");
  } else {
    const std::string syncHost = formatSyncServerLabel();
    struct P2Pane {
      int py;
      bool top;
      const char* tag;
      const char* btn;
      const char* desc;
      const char* cardTitle;
      const char* cardSub;
      const char* paddle;
    };
    const P2Pane panes[2] = {
        {TOP_Y, true, "CLOUD SYNC", "SYNC NOW", "Sync reading progress & clippings over Wi-Fi", "SYNC SERVER",
         syncHost.c_str(), "SYNC"},
        {BOT_Y, false, "DAILY DIGEST", "FETCH PAPER", "Download Today's CrossPaper & open immediately", "CROSSPAPER",
         "The Verge Full Feed", "PULL"},
    };
    for (const auto& p : panes) {
      fillBenDayRect(renderer, canvasX, p.py, canvasW, PANE_H, p.top ? 8 : 6);
      drawCornerTagAt(canvasX, p.py, p.tag);
      drawHorizPaddleFlag(paddleX, p.top ? TOP_Y : (480 - 24), p.top, p.paddle);

      constexpr int pillW = 260;
      constexpr int pillH = 32;
      renderer.fillRect(canvasX + 18, p.py + 40, pillW, pillH, true);
      centerText(renderer, UI_10_FONT_ID, canvasX + 18 + pillW / 2,
                 centeredTextY(renderer, UI_10_FONT_ID, p.py + 40, pillH, EpdFontFamily::BOLD), p.btn, false,
                 EpdFontFamily::BOLD);

      comicBox(renderer, canvasX + 18, p.py + 84, 290, 92, 4);
      UITheme::drawCenteredWrappedText(renderer, Rect{canvasX + 30, p.py + 94, 266, 72}, SMALL_FONT_ID, p.desc, 3, true,
                                       EpdFontFamily::REGULAR);

      const int cardW = canvasW - 348;
      comicBox(renderer, canvasX + 330, p.py + 40, cardW, 136, 4);
      renderer.drawText(UI_10_FONT_ID, canvasX + 348, p.py + 62, p.cardTitle, true, EpdFontFamily::BOLD);
      const std::string sub = renderer.truncatedText(SMALL_FONT_ID, p.cardSub, cardW - 36);
      renderer.drawText(SMALL_FONT_ID, canvasX + 348, p.py + 104, sub.c_str(), true);
    }
  }

  renderer.displayBuffer(cleanInitialRefresh && !firstRenderDone ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  renderer.setOrientation(prevOrient);

  if (!firstRenderDone) {
    firstRenderDone = true;
    requestUpdate();
  } else if (!recentsLoaded && !recentsLoading) {
    comicLoadCovers();
    requestUpdate();
  }
}

void HomeActivity::loopComic() {
  const bool sideLeft = mappedInput.wasReleased(MappedInputManager::Button::Up);
  const bool sideRight = mappedInput.wasReleased(MappedInputManager::Button::Down);
  const bool swapPaddles = (SETTINGS.homeOrientation == 1);  // Landscape CCW puts BTN_DOWN on top, BTN_UP on bottom
  const bool topAction = swapPaddles ? sideRight : sideLeft;
  const bool botAction = swapPaddles ? sideLeft : sideRight;
  const bool btn1 = mappedInput.wasReleased(MappedInputManager::Button::Back);
  const bool btn2 = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
  const bool btn3 = mappedInput.wasReleased(MappedInputManager::Button::Left);
  const bool btn4 = mappedInput.wasReleased(MappedInputManager::Button::Right);

  const int bi = comicBookIdx();
  const int pi = comicPaperIdx();

  if (comicPage == 0) {
    if (topAction) {
      if (bi >= 0) {
        onRecentBookSelected(recentBooks[bi].path);
      } else {
        onLibraryOpen();
      }
      return;
    }
    if (botAction) {
      if (pi >= 0) {
        onRecentBookSelected(recentBooks[pi].path);
      } else {
        onOpdsBrowserOpen();
      }
      return;
    }
    if (btn1) return onLibraryOpen();
    if (btn2) return onOpdsBrowserOpen();
    if (btn3) return onFileTransferOpen();
    if (btn4) {
      comicPage = 1;
      requestUpdate();
      return;
    }
  } else {
    if (topAction) return onSyncProgress();
    if (botAction) return onFetchPaper();
    if (btn1) return onFileBrowserOpen();
    if (btn2) return onPluginsOpen();
    if (btn3) return onSettingsOpen();
    if (btn4) {
      comicPage = 0;
      requestUpdate();
      return;
    }
  }
}

void HomeActivity::onFetchPaper() {
  activityManager.replaceActivity(std::make_unique<QuickFetchPaperActivity>(renderer, mappedInput));
}

void HomeActivity::onSyncProgress() {
  const int idx = comicBookIdx();
  if (idx < 0) return;
  const std::string path = recentBooks[idx].path;

  CrossPointPosition pos{};
  SavedProgressPosition koPos{};
  {
    RenderLock lock;
    auto epub = std::make_shared<Epub>(path, "/.crosspoint");
    if (!epub->load(false, true)) {
      LOG_ERR("HOME", "Sync: cannot load %s", path.c_str());
      return;
    }
    HalFile f;
    if (Storage.openFileForRead("HOME", epub->getCachePath() + "/progress.bin", f)) {
      uint8_t data[10];
      const int n = f.read(data, sizeof(data));
      if (n == 4 || n == 6 || n == 10) {
        pos.spineIndex = data[0] + (data[1] << 8);
        pos.pageNumber = data[2] + (data[3] << 8);
        if (pos.pageNumber == UINT16_MAX) pos.pageNumber = 0;
        if (n >= 6) pos.totalPages = data[4] + (data[5] << 8);
        if (n == 10) {
          pos.visibleTextOffset = static_cast<uint32_t>(data[6]) | (static_cast<uint32_t>(data[7]) << 8) |
                                  (static_cast<uint32_t>(data[8]) << 16) | (static_cast<uint32_t>(data[9]) << 24);
          pos.hasVisibleTextOffset = true;
        }
      }
    }
    GfxRenderer::FrameBufferLoan loan(renderer);
    koPos = ProgressMapper::toSavedProgress(epub, pos);
  }
  activityManager.replaceActivity(std::make_unique<KOReaderSyncActivity>(
      renderer, mappedInput, path, pos, std::move(koPos), std::string(), /*pluginEventsOnly=*/false,
      /*returnHome=*/true));
}
