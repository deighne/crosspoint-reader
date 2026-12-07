#include "ComicTheme.h"

#include <GfxRenderer.h>
#include <HalGPIO.h>

#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr int COMIC_BORDER_W = 2;
constexpr int COMIC_SHADOW_OFFSET = 3;

void drawComicPanelBox(const GfxRenderer& renderer, const int x, const int y, const int w, const int h,
                       const bool inverted, const bool drawShadow) {
  if (drawShadow) {
    renderer.fillRect(x + COMIC_SHADOW_OFFSET, y + COMIC_SHADOW_OFFSET, w, h, true);
  }
  renderer.fillRect(x, y, w, h, inverted);
  renderer.drawRect(x, y, w, h, COMIC_BORDER_W, !inverted);
  if (inverted) {
    // Keep an outer crisp black border when the interior is filled black.
    renderer.drawRect(x, y, w, h, COMIC_BORDER_W, true);
  }
}
}  // namespace

void ComicTheme::drawSubHeader(const GfxRenderer& renderer, const Rect rect, const char* label,
                               const char* rightLabel) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
  const int textY = rect.y + (rect.height - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
  if (label && label[0] != '\0') {
    renderer.drawText(UI_10_FONT_ID, rect.x + metrics.headerSidePadding, textY, label, true, EpdFontFamily::BOLD);
  }
  if (rightLabel && rightLabel[0] != '\0') {
    const int rw = renderer.getTextWidth(UI_10_FONT_ID, rightLabel, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, rect.x + rect.width - metrics.headerSidePadding - rw, textY, rightLabel, true,
                      EpdFontFamily::BOLD);
  }
  renderer.fillRect(rect.x, rect.y + rect.height - COMIC_BORDER_W, rect.width, COMIC_BORDER_W, true);
}

void ComicTheme::drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2, const char* btn3,
                                 const char* btn4) const {
  if (gpio.hasTouch()) {
    return;
  }

  const GfxRenderer::Orientation origOrientation = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);

  const int pageHeight = renderer.getScreenHeight();
  const int screenWidth = renderer.getScreenWidth();
  constexpr int barHeight = 40;
  const int barTop = pageHeight - barHeight;
  const int colW = screenWidth / 4;
  const char* labels[] = {btn1, btn2, btn3, btn4};
  const bool grayscale = renderer.getRenderMode() != GfxRenderer::BW && !renderer.grayPlanesAreAbsolute();

  if (grayscale) {
    renderer.fillRect(0, barTop, screenWidth, barHeight, true);
    renderer.setOrientation(origOrientation);
    return;
  }

  // Compact 1-2-3-4 dock matching the Home screen's bottom action bar.
  renderer.fillRect(0, barTop, screenWidth, barHeight, false);
  renderer.fillRect(0, barTop, screenWidth, 2, true);

  for (int i = 0; i < 4; i++) {
    const int x = i * colW;
    if (i > 0) {
      renderer.fillRect(x, barTop + 2, 2, barHeight - 2, true);
    }
    if (labels[i] != nullptr && labels[i][0] != '\0') {
      // Flush [1..4] corner badge in the top-left of each cell, matching HomeComic.
      constexpr int badgeSize = 18;
      const int bx = (i == 0) ? x : (x + 2);
      const int by = barTop + 2;
      renderer.fillRect(bx, by, badgeSize, badgeSize, true);
      char num[2] = {static_cast<char>('1' + i), '\0'};
      const int nw = renderer.getTextWidth(SMALL_FONT_ID, num);
      const int nh = renderer.getTextHeight(SMALL_FONT_ID);
      renderer.drawText(SMALL_FONT_ID, bx + (badgeSize - nw) / 2, by + (badgeSize - nh) / 2 - 2, num, false);

      drawHintLabel(renderer, UI_10_FONT_ID, labels[i], x + 20, colW - 22, barTop + 2, barHeight - 4);
    }
  }

  renderer.setOrientation(origOrientation);
}

void ComicTheme::drawSideButtonHints(const GfxRenderer& renderer, const char* topBtn, const char* bottomBtn) const {
  if (gpio.hasTouch()) {
    return;
  }

  const int screenWidth = renderer.getScreenWidth();
  constexpr int buttonWidth = ComicMetrics::values.sideButtonHintsWidth;
  constexpr int buttonHeight = 80;
  constexpr int buttonMargin = 6;
  const char* labels[] = {topBtn, bottomBtn};

  if (gpio.hasEdgeSideButtons()) {
    constexpr int x3ButtonY = 155;
    if (topBtn != nullptr && topBtn[0] != '\0') {
      const int leftX = buttonMargin;
      drawComicPanelBox(renderer, leftX, x3ButtonY, buttonWidth, buttonHeight, false, true);
      const int textWidth = renderer.getTextWidth(SMALL_FONT_ID, topBtn, EpdFontFamily::BOLD);
      const int textHeight = renderer.getTextHeight(SMALL_FONT_ID);
      renderer.drawTextRotated90CW(SMALL_FONT_ID, leftX + (buttonWidth - textHeight) / 2,
                                   x3ButtonY + (buttonHeight + textWidth) / 2, topBtn, true, EpdFontFamily::BOLD);
    }
    if (bottomBtn != nullptr && bottomBtn[0] != '\0') {
      const int rightX = screenWidth - buttonMargin - buttonWidth;
      drawComicPanelBox(renderer, rightX, x3ButtonY, buttonWidth, buttonHeight, false, true);
      const int textWidth = renderer.getTextWidth(SMALL_FONT_ID, bottomBtn, EpdFontFamily::BOLD);
      const int textHeight = renderer.getTextHeight(SMALL_FONT_ID);
      renderer.drawTextRotated90CW(SMALL_FONT_ID, rightX + (buttonWidth - textHeight) / 2,
                                   x3ButtonY + (buttonHeight + textWidth) / 2, bottomBtn, true, EpdFontFamily::BOLD);
    }
    return;
  }

  constexpr int topButtonY = 345;
  constexpr int gap = 6;
  const int x = screenWidth - buttonMargin - buttonWidth;
  for (int i = 0; i < 2; i++) {
    if (labels[i] != nullptr && labels[i][0] != '\0') {
      const int y = topButtonY + i * (buttonHeight + gap);
      drawComicPanelBox(renderer, x, y, buttonWidth, buttonHeight, false, true);
      const int textWidth = renderer.getTextWidth(SMALL_FONT_ID, labels[i], EpdFontFamily::BOLD);
      const int textHeight = renderer.getTextHeight(SMALL_FONT_ID);
      renderer.drawTextRotated90CW(SMALL_FONT_ID, x + (buttonWidth - textHeight) / 2, y + (buttonHeight + textWidth) / 2,
                                   labels[i], true, EpdFontFamily::BOLD);
    }
  }
}

void ComicTheme::drawButtonMenu(GfxRenderer& renderer, const Rect rect, const int buttonCount, const int selectedIndex,
                                const std::function<std::string(int index)>& buttonLabel,
                                const std::function<UIIcon(int index)>&) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int rowHeight = metrics.menuRowHeight;
  const int spacing = metrics.menuSpacing;
  const int textOffsetY = (rowHeight - renderer.getLineHeight(UI_12_FONT_ID)) / 2;

  for (int i = 0; i < buttonCount; i++) {
    const int rowY = rect.y + i * (rowHeight + spacing);
    const bool selected = (i == selectedIndex);
    drawComicPanelBox(renderer, rect.x, rowY, rect.width, rowHeight, selected, selected);
    const std::string label = buttonLabel(i);
    renderer.drawText(UI_12_FONT_ID, rect.x + metrics.listSidePadding, rowY + textOffsetY, label.c_str(), !selected,
                      EpdFontFamily::BOLD);
  }
}

Rect ComicTheme::drawPopup(const GfxRenderer& renderer, const char* message) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int marginX = metrics.popupMarginX;
  const int marginY = metrics.popupMarginY;
  const int y = static_cast<int>(renderer.getScreenHeight() * metrics.popupTopOffsetRatio);
  const int textWidth = renderer.getTextWidth(UI_12_FONT_ID, message, EpdFontFamily::BOLD);
  const int textHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int w = textWidth + marginX * 2;
  const int h = textHeight + marginY * 2;
  const int x = (renderer.getScreenWidth() - w) / 2;

  // Hard comic drop shadow + 2px black panel frame + crisp white interior.
  renderer.fillRect(x + 4, y + 4, w, h, true);
  renderer.fillRect(x, y, w, h, false);
  renderer.drawRect(x, y, w, h, COMIC_BORDER_W, true);

  const int textX = x + (w - textWidth) / 2;
  const int textY = y + marginY + metrics.popupTextBaselineOffsetY;
  renderer.drawText(UI_12_FONT_ID, textX, textY, message, true, EpdFontFamily::BOLD);
  renderer.displayBuffer();
  return Rect{x, y, w, h};
}

void ComicTheme::drawTextField(const GfxRenderer& renderer, const Rect rect, const int textWidth, const bool cursorMode,
                               const int contentStartX, const int contentWidth) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  renderer.fillRect(rect.x + COMIC_SHADOW_OFFSET, rect.y + COMIC_SHADOW_OFFSET, rect.width, rect.height, true);
  renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
  renderer.drawRect(rect.x, rect.y, rect.width, rect.height,
                    cursorMode ? metrics.textFieldCursorThickness : metrics.textFieldNormalThickness, true);
  const int lineY = rect.y + rect.height - 6;
  const int startX = contentStartX > 0 ? contentStartX : rect.x + metrics.textFieldHorizontalPadding;
  const int width = contentWidth > 0 ? contentWidth : textWidth;
  if (width > 0) {
    renderer.fillRect(startX, lineY, width, 2, true);
  }
}
