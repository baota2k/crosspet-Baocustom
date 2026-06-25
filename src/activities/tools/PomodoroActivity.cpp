#include "PomodoroActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "components/UITheme.h"
#include "fontIds.h"

// ─── Big 7-segment digit rendering ──────────────────────────────────────────
// The countdown is drawn as oversized 7-segment digits (built from filled
// rectangles) so the time fills the screen and stays readable from a distance.

// Segment bitmask per glyph, bit order a,b,c,d,e,f,g (a = MSB / bit6).
//   aaa
//  f   b
//   ggg
//  e   c
//   ddd
static const uint8_t SEVEN_SEG[10] = {
    0b1111110,  // 0  a b c d e f
    0b0110000,  // 1  b c
    0b1101101,  // 2  a b d e g
    0b1111001,  // 3  a b c d g
    0b0110011,  // 4  b c f g
    0b1011011,  // 5  a c d f g
    0b1011111,  // 6  a c d e f g
    0b1110000,  // 7  a b c
    0b1111111,  // 8  a b c d e f g
    0b1111011,  // 9  a b c d f g
};

// Draw a single big glyph ('0'-'9' or ':') into the cell at (x,y) of size w×h
// with segment thickness t. `black` selects the ink colour (false = white).
static void drawBigGlyph(GfxRenderer& renderer, char c, int x, int y, int w, int h, int t, bool black) {
  if (c == ':') {
    const int dot = t;
    const int cx = x + (w - dot) / 2;
    renderer.fillRect(cx, y + h / 3 - dot / 2, dot, dot, black);
    renderer.fillRect(cx, y + 2 * h / 3 - dot / 2, dot, dot, black);
    return;
  }
  if (c < '0' || c > '9') return;
  const uint8_t s = SEVEN_SEG[c - '0'];
  const int midY = y + (h - t) / 2;
  if (s & 0b1000000) renderer.fillRect(x + t, y, w - 2 * t, t, black);                 // a top
  if (s & 0b0100000) renderer.fillRect(x + w - t, y + t, t, midY - (y + t), black);     // b top-right
  if (s & 0b0010000) renderer.fillRect(x + w - t, midY, t, (y + h - t) - midY, black);  // c bottom-right
  if (s & 0b0001000) renderer.fillRect(x + t, y + h - t, w - 2 * t, t, black);          // d bottom
  if (s & 0b0000100) renderer.fillRect(x, midY, t, (y + h - t) - midY, black);          // e bottom-left
  if (s & 0b0000010) renderer.fillRect(x, y + t, t, midY - (y + t), black);             // f top-left
  if (s & 0b0000001) renderer.fillRect(x + t, midY, w - 2 * t, t, black);               // g middle
}

// Draw a "MM:SS" string centred horizontally, vertically anchored at top=y.
// `black` selects the ink colour (false = white digits, e.g. on a black panel).
static void drawBigTime(GfxRenderer& renderer, const char* str, int areaX, int areaW, int y,
                        int digitW, int digitH, int thickness, int gap, bool black) {
  const int colonW = digitW / 2;
  // Measure total width
  int total = 0;
  for (const char* p = str; *p; ++p) {
    total += (*p == ':') ? colonW : digitW;
    if (*(p + 1)) total += gap;
  }
  int x = areaX + (areaW - total) / 2;
  for (const char* p = str; *p; ++p) {
    if (*p == ':') {
      drawBigGlyph(renderer, ':', x, y, colonW, digitH, thickness, black);
      x += colonW + gap;
    } else {
      drawBigGlyph(renderer, *p, x, y, digitW, digitH, thickness, black);
      x += digitW + gap;
    }
  }
}

uint32_t PomodoroActivity::getRemainingMs() const {
  if (state == State::IDLE) return totalDurationMs;
  if (state == State::PAUSED) return totalDurationMs - pausedElapsedMs;

  unsigned long elapsed = pausedElapsedMs + (millis() - timerStartMs);
  if (elapsed >= totalDurationMs) return 0;
  return totalDurationMs - elapsed;
}

void PomodoroActivity::startTimer(State newState, uint32_t durationMs) {
  state = newState;
  totalDurationMs = durationMs;
  pausedElapsedMs = 0;
  timerStartMs = millis();
  lastRenderMs = millis();
  requestUpdate();
}

void PomodoroActivity::advanceState() {
  if (state == State::FOCUS || (state == State::PAUSED && pausedFrom == State::FOCUS)) {
    completedSessions++;
    if (completedSessions >= SESSIONS_BEFORE_LONG_BREAK) {
      completedSessions = 0;
      startTimer(State::LONG_BREAK, longBreakDurationMs);
    } else {
      startTimer(State::SHORT_BREAK, shortBreakDurationMs);
    }
  } else {
    // After any break, start focus
    startTimer(State::FOCUS, focusDurationMs);
  }
}

const char* PomodoroActivity::getStateLabel() const {
  switch (state) {
    case State::IDLE:
      return tr(STR_READY);
    case State::FOCUS:
      return tr(STR_FOCUS);
    case State::SHORT_BREAK:
      return tr(STR_SHORT_BREAK);
    case State::LONG_BREAK:
      return tr(STR_LONG_BREAK);
    case State::PAUSED:
      return tr(STR_PAUSED);
  }
  return "";
}

void PomodoroActivity::onEnter() {
  Activity::onEnter();
  state = State::IDLE;
  totalDurationMs = focusDurationMs;
  completedSessions = 0;
  pausedElapsedMs = 0;
  selectedField = IdleField::FOCUS;
  requestUpdate();
}

void PomodoroActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    switch (state) {
      case State::IDLE:
        // Cycle which duration field is selected for editing
        selectedField = (IdleField)(((int)selectedField + 1) % 3);
        requestUpdate();
        break;
      case State::FOCUS:
      case State::SHORT_BREAK:
      case State::LONG_BREAK:
        pausedFrom = state;
        pausedElapsedMs += (millis() - timerStartMs);
        state = State::PAUSED;
        requestUpdate();
        break;
      case State::PAUSED:
        state = pausedFrom;
        timerStartMs = millis();
        lastRenderMs = millis();
        requestUpdate();
        break;
    }
  }

  // In IDLE: Right = Start (check FIRST to avoid button conflict with navigator);
  // Up/Down adjusts the selected duration field
  if (state == State::IDLE) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      startTimer(State::FOCUS, focusDurationMs);
      return;
    }

    // Use direct Up/Down checks — NOT buttonNavigator which also triggers on Right
    auto adjustField = [&](int delta) {
      constexpr uint32_t STEP = 5 * 60 * 1000;
      constexpr uint32_t MIN_MS = 5 * 60 * 1000;
      constexpr uint32_t MAX_MS = 60 * 60 * 1000;
      uint32_t* target = nullptr;
      if (selectedField == IdleField::FOCUS)       target = &focusDurationMs;
      else if (selectedField == IdleField::SHORT_BREAK) target = &shortBreakDurationMs;
      else                                          target = &longBreakDurationMs;
      uint32_t next = *target + (uint32_t)(delta * (int)STEP);
      if (next >= MIN_MS && next <= MAX_MS) {
        *target = next;
        totalDurationMs = focusDurationMs;
        requestUpdate();
      }
    };
    if (mappedInput.wasReleased(MappedInputManager::Button::Up))   adjustField(-1);
    if (mappedInput.wasReleased(MappedInputManager::Button::Down)) adjustField(+1);
  }

  // Skip button (Right) during running or paused states
  if (state != State::IDLE && mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    advanceState();
    return;
  }

  // Check if timer expired
  if (state == State::FOCUS || state == State::SHORT_BREAK || state == State::LONG_BREAK) {
    if (getRemainingMs() == 0) {
      advanceState();
      return;
    }

    // Refresh display: every 30s normally, every 1s in last 60 seconds
    uint32_t remaining = getRemainingMs();
    unsigned long refreshInterval = (remaining <= 60000) ? 1000 : 30000;
    if (millis() - lastRenderMs >= refreshInterval) {
      lastRenderMs = millis();
      requestUpdate();
    }
  }
}

void PomodoroActivity::render(RenderLock&&) {
  // Render the whole Pomodoro screen in landscape so the countdown can fill the
  // long edge of the panel. The previous orientation is restored before exit so
  // other activities are unaffected.
  const auto origOrientation = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Orientation::LandscapeCounterClockwise);

  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();

  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_POMODORO));

  const int contentTop = metrics.topPadding + metrics.headerHeight;
  const int contentBottom = pageHeight - metrics.buttonHintsHeight;
  const int contentCenter = (contentTop + contentBottom) / 2;

  const int labelHeight = renderer.getLineHeight(UI_10_FONT_ID);

  if (state == State::IDLE) {
    // IDLE: show all three durations as an editable list
    // Confirm = select field, Up/Down = adjust, Right = Start
    const int rowH = labelHeight + 10;
    const int listTop = contentCenter - (3 * rowH) / 2;
    const int labelX = pageWidth / 2 - 110;  // left-align labels near centre

    struct { const char* name; uint32_t ms; IdleField field; } rows[3] = {
      {tr(STR_POMO_FOCUS_LABEL), focusDurationMs,      IdleField::FOCUS},
      {tr(STR_POMO_SHORT_BREAK), shortBreakDurationMs, IdleField::SHORT_BREAK},
      {tr(STR_POMO_LONG_BREAK),  longBreakDurationMs,  IdleField::LONG_BREAK},
    };

    for (int i = 0; i < 3; i++) {
      const int y = listTop + i * rowH;
      const bool selected = (rows[i].field == selectedField);
      char buf[48];
      snprintf(buf, sizeof(buf), tr(STR_POMO_DURATION_FMT), rows[i].name, (unsigned long)(rows[i].ms / 60000));
      if (selected) {
        // Black fill selection — CrossPet theme style
        renderer.fillRect(0, y - 2, pageWidth, rowH, true);
        renderer.drawText(UI_10_FONT_ID, labelX, y, buf, false);
      } else {
        renderer.drawText(UI_10_FONT_ID, labelX, y, buf, true);
      }
    }
  } else {
    // Running / paused: full-screen MM:SS countdown (black digits on white, no
    // progress ring).
    uint32_t remaining = getRemainingMs();
    int minutes = remaining / 60000;
    int seconds = (remaining % 60000) / 1000;
    char timeBuf[6];
    snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", minutes, seconds);

    // State label above the clock
    renderer.drawCenteredText(UI_12_FONT_ID, contentTop + 8, getStateLabel(), true, EpdFontFamily::BOLD);

    // Reserve space: label on top, session dots at the bottom.
    const int dotSize = 14;
    const int dotsGap = 28;
    const int clockTop = contentTop + 8 + labelHeight + 12;
    const int clockBottom = contentBottom - dotSize - dotsGap;

    // Big-digit geometry — a touch smaller with generous side margins so the
    // time never runs off the edges.
    const int sideMargin = 60;
    const int availW = pageWidth - 2 * sideMargin;
    const int availH = clockBottom - clockTop;
    int digitH = (availH * 9) / 10;
    if (digitH > 210) digitH = 210;
    int digitW = (digitH * 3) / 5;
    int gap = digitW / 6;
    int thickness = digitH / 8;
    // "MM:SS" = 4 digits + 1 colon (half-width) + 4 gaps
    int totalW = 4 * digitW + digitW / 2 + 4 * gap;
    if (totalW > availW) {
      digitW = digitW * availW / totalW;
      gap = gap * availW / totalW;
      thickness = thickness * availW / totalW;
      digitH = digitH * availW / totalW;
    }
    if (thickness < 2) thickness = 2;

    const int clockMid = (clockTop + clockBottom) / 2;
    const int timeTop = clockMid - digitH / 2;
    drawBigTime(renderer, timeBuf, sideMargin, availW, timeTop, digitW, digitH, thickness, gap, true);

    // Session dots below the clock
    const int dotsY = clockBottom + dotsGap / 2;
    const int dotSpacing = 12;
    const int totalDotsWidth = SESSIONS_BEFORE_LONG_BREAK * dotSize + (SESSIONS_BEFORE_LONG_BREAK - 1) * dotSpacing;
    const int dotsX = (pageWidth - totalDotsWidth) / 2;
    for (int i = 0; i < SESSIONS_BEFORE_LONG_BREAK; i++) {
      int x = dotsX + i * (dotSize + dotSpacing);
      if (i < completedSessions) renderer.fillRect(x, dotsY, dotSize, dotSize, true);
      else                       renderer.drawRect(x, dotsY, dotSize, dotSize, true);
    }
  }

  const char* btn1 = tr(STR_BACK);
  const char* btn2 = "";
  const char* btn3 = "";
  const char* btn4 = "";

  switch (state) {
    case State::IDLE:
      btn2 = tr(STR_SELECT);
      btn3 = tr(STR_DIR_UP);
      btn4 = tr(STR_POMO_START);
      break;
    case State::FOCUS:
    case State::SHORT_BREAK:
    case State::LONG_BREAK:
      btn2 = tr(STR_PAUSE);
      btn4 = tr(STR_SKIP);
      break;
    case State::PAUSED:
      btn2 = tr(STR_RESUME);
      btn4 = tr(STR_SKIP);
      break;
  }

  const auto labels = mappedInput.mapLabels(btn1, btn2, btn3, btn4);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer();

  // Restore the caller's orientation so subsequent activities render normally.
  renderer.setOrientation(origOrientation);
}
