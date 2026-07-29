#include <HalDisplay.h>
#include <HalGPIO.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

// Global HalDisplay instance
HalDisplay display;

#if CROSSPOINT_M5PAPERMONO
namespace {
uint8_t* allocateDisplayBuffer(size_t size) {
  auto* buffer = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!buffer) {
    buffer = static_cast<uint8_t*>(malloc(size));
  }
  return buffer;
}

m5gfx::epd_mode_t convertRefreshMode(HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::FULL_REFRESH:
      return m5gfx::epd_mode_t::epd_quality;
    case HalDisplay::HALF_REFRESH:
      return m5gfx::epd_mode_t::epd_text;
    case HalDisplay::FAST_REFRESH:
    default:
      return m5gfx::epd_mode_t::epd_fast;
  }
}
}  // namespace

HalDisplay::HalDisplay() = default;

HalDisplay::~HalDisplay() {
  heap_caps_free(frameBuffer);
  heap_caps_free(grayscaleBase);
  heap_caps_free(grayscaleLsb);
  heap_caps_free(grayscaleMsb);
}

void HalDisplay::begin(bool seamless) {
  (void)seamless;
  M5.Display.setRotation(1);
  M5.Display.setAutoDisplay(false);
  M5.Display.setBrightness(M5PAPERMONO_FRONTLIGHT);

  if (!frameBuffer) {
    frameBuffer = allocateDisplayBuffer(BUFFER_SIZE);
  }
  if (!frameBuffer) {
    LOG_ERR("EPD", "Failed to allocate %u-byte PaperMono framebuffer", BUFFER_SIZE);
    return;
  }
  memset(frameBuffer, 0xFF, BUFFER_SIZE);
  LOG_INF("EPD", "PaperMono display ready: buffer=%ux%u panel=%dx%d frontlight=%u", DISPLAY_WIDTH, DISPLAY_HEIGHT,
          M5.Display.width(), M5.Display.height(), M5PAPERMONO_FRONTLIGHT);
}

void HalDisplay::clearScreen(uint8_t color) const {
  if (frameBuffer) memset(frameBuffer, color, BUFFER_SIZE);
}

void HalDisplay::drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           bool fromProgmem) const {
  if (!frameBuffer || !imageData || x >= DISPLAY_WIDTH || y >= DISPLAY_HEIGHT) return;
  const uint16_t srcWidthBytes = (w + 7) / 8;
  const uint16_t copyWidthBytes = std::min<uint16_t>(srcWidthBytes, DISPLAY_WIDTH_BYTES - (x / 8));
  const uint16_t copyHeight = std::min<uint16_t>(h, DISPLAY_HEIGHT - y);
  for (uint16_t row = 0; row < copyHeight; ++row) {
    const uint8_t* src = imageData + static_cast<uint32_t>(row) * srcWidthBytes;
    uint8_t* dst = frameBuffer + static_cast<uint32_t>(y + row) * DISPLAY_WIDTH_BYTES + (x / 8);
    if (fromProgmem) {
      for (uint16_t i = 0; i < copyWidthBytes; ++i) dst[i] = pgm_read_byte(src + i);
    } else {
      memcpy(dst, src, copyWidthBytes);
    }
  }
}

void HalDisplay::drawImageTransparent(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                      bool fromProgmem) const {
  if (!frameBuffer || !imageData || x >= DISPLAY_WIDTH || y >= DISPLAY_HEIGHT) return;
  const uint16_t srcWidthBytes = (w + 7) / 8;
  const uint16_t copyWidthBytes = std::min<uint16_t>(srcWidthBytes, DISPLAY_WIDTH_BYTES - (x / 8));
  const uint16_t copyHeight = std::min<uint16_t>(h, DISPLAY_HEIGHT - y);
  for (uint16_t row = 0; row < copyHeight; ++row) {
    const uint8_t* src = imageData + static_cast<uint32_t>(row) * srcWidthBytes;
    uint8_t* dst = frameBuffer + static_cast<uint32_t>(y + row) * DISPLAY_WIDTH_BYTES + (x / 8);
    for (uint16_t i = 0; i < copyWidthBytes; ++i) {
      const uint8_t value = fromProgmem ? pgm_read_byte(src + i) : src[i];
      dst[i] &= value;
    }
  }
}

void HalDisplay::pushMonochromeBuffer(const uint8_t* buffer) {
  static constexpr m5gfx::rgb888_t palette[2] = {m5gfx::rgb888_t(0, 0, 0), m5gfx::rgb888_t(255, 255, 255)};
  M5.Display.pushImage(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, buffer, m5gfx::color_depth_t::palette_1bit, palette);
}

void HalDisplay::displayBuffer(RefreshMode mode, bool turnOffScreen) {
  if (!frameBuffer) return;
  // The panel contents survive a controller reset, but M5GFX's differential
  // state does not. Establish a known optical/controller state before the
  // first fast update; subsequent UI and page turns use the requested mode.
  M5.Display.setEpdMode(needsInitialFullRefresh ? m5gfx::epd_mode_t::epd_quality : convertRefreshMode(mode));
  pushMonochromeBuffer(frameBuffer);
  M5.Display.display();
  M5.Display.waitDisplay();
  needsInitialFullRefresh = false;
  if (turnOffScreen) M5.Display.powerSave(true);
}

void HalDisplay::refreshDisplay(RefreshMode mode, bool turnOffScreen) { displayBuffer(mode, turnOffScreen); }

void HalDisplay::deepSleep() {
  M5.Display.setBrightness(0);
  M5.Display.sleep();
  M5.Display.waitDisplay();
}

uint8_t* HalDisplay::getFrameBuffer() const { return frameBuffer; }

bool HalDisplay::ensureGrayscaleBuffers() {
  if (!grayscaleBase) grayscaleBase = allocateDisplayBuffer(BUFFER_SIZE);
  if (!grayscaleLsb) grayscaleLsb = allocateDisplayBuffer(BUFFER_SIZE);
  if (!grayscaleMsb) grayscaleMsb = allocateDisplayBuffer(BUFFER_SIZE);
  return grayscaleBase && grayscaleLsb && grayscaleMsb;
}

void HalDisplay::displayGrayscaleBase(RefreshMode fallback, bool turnOffScreen) {
  if (ensureGrayscaleBuffers() && frameBuffer) memcpy(grayscaleBase, frameBuffer, BUFFER_SIZE);
  displayBuffer(fallback, turnOffScreen);
}

void HalDisplay::preconditionGrayscale() {}

void HalDisplay::preconditionGrayscale(uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
  (void)x;
  (void)y;
  (void)w;
  (void)h;
}

void HalDisplay::copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer) {
  copyGrayscaleLsbBuffers(lsbBuffer);
  copyGrayscaleMsbBuffers(msbBuffer);
}

void HalDisplay::copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer) {
  if (ensureGrayscaleBuffers() && lsbBuffer) memcpy(grayscaleLsb, lsbBuffer, BUFFER_SIZE);
}

void HalDisplay::copyGrayscaleMsbBuffers(const uint8_t* msbBuffer) {
  if (ensureGrayscaleBuffers() && msbBuffer) memcpy(grayscaleMsb, msbBuffer, BUFFER_SIZE);
}

void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* bwBuffer) { (void)bwBuffer; }

void HalDisplay::displayGrayBuffer(bool turnOffScreen) {
  // Crosspoint has already displayed the readable monochrome base page before
  // this overlay. Its custom LSB/MSB grayscale convention is not compatible
  // with M5GFX's SSD1677 4-gray state machine yet and produces full-screen
  // noise after the otherwise-correct reader frame, so retain the BW result.
  static bool logged = false;
  if (!logged) {
    LOG_INF("EPD", "PaperMono grayscale overlay disabled; retaining monochrome frame");
    logged = true;
  }
  if (turnOffScreen) M5.Display.powerSave(true);
}

void HalDisplay::writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* rows, uint16_t yStart, uint16_t numRows) {
  (void)lsbPlane;
  (void)rows;
  (void)yStart;
  (void)numRows;
}

bool HalDisplay::supportsStripGrayscale() const { return false; }

uint16_t HalDisplay::getDisplayWidth() const { return DISPLAY_WIDTH; }
uint16_t HalDisplay::getDisplayHeight() const { return DISPLAY_HEIGHT; }
uint16_t HalDisplay::getDisplayWidthBytes() const { return DISPLAY_WIDTH_BYTES; }
uint32_t HalDisplay::getBufferSize() const { return BUFFER_SIZE; }

#else
HalDisplay::HalDisplay() : einkDisplay(EPD_SCLK, EPD_MOSI, EPD_CS, EPD_DC, EPD_RST, EPD_BUSY) {}

HalDisplay::~HalDisplay() {}

void HalDisplay::begin(bool seamless) {
  // Set X3-specific panel mode before initializing.
  if (gpio.deviceIsX3()) {
    einkDisplay.setDisplayX3();
  }

  einkDisplay.begin();

  if (seamless) {
    // Defuse the SDK's X3 _x3InitialFullSyncsRemaining counter (no-op on X4)
    // so the first paint isn't promoted to FULL (~770ms). Skips the wakeup-
    // gated requestResync() below for the same reason.
    einkDisplay.skipInitialResync();
    return;
  }
  // Request resync after specific wakeup events to ensure clean display state.
  const auto wakeupReason = gpio.getWakeupReason();
  if (wakeupReason == HalGPIO::WakeupReason::PowerButton || wakeupReason == HalGPIO::WakeupReason::AfterFlash ||
      wakeupReason == HalGPIO::WakeupReason::Other) {
    einkDisplay.requestResync();
  }
}

void HalDisplay::clearScreen(uint8_t color) const { einkDisplay.clearScreen(color); }

void HalDisplay::drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           bool fromProgmem) const {
  einkDisplay.drawImage(imageData, x, y, w, h, fromProgmem);
}

void HalDisplay::drawImageTransparent(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                      bool fromProgmem) const {
  einkDisplay.drawImageTransparent(imageData, x, y, w, h, fromProgmem);
}

EInkDisplay::RefreshMode convertRefreshMode(HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::FULL_REFRESH:
      return EInkDisplay::FULL_REFRESH;
    case HalDisplay::HALF_REFRESH:
      return EInkDisplay::HALF_REFRESH;
    case HalDisplay::FAST_REFRESH:
    default:
      return EInkDisplay::FAST_REFRESH;
  }
}

void HalDisplay::displayBuffer(HalDisplay::RefreshMode mode, bool turnOffScreen) {
  if (gpio.deviceIsX3() && mode == RefreshMode::HALF_REFRESH) {
    einkDisplay.requestResync(1);
  }

  einkDisplay.displayBuffer(convertRefreshMode(mode), turnOffScreen);
}

void HalDisplay::refreshDisplay(HalDisplay::RefreshMode mode, bool turnOffScreen) {
  if (gpio.deviceIsX3() && mode == RefreshMode::HALF_REFRESH) {
    einkDisplay.requestResync(1);
  }

  einkDisplay.refreshDisplay(convertRefreshMode(mode), turnOffScreen);
}

void HalDisplay::deepSleep() { einkDisplay.deepSleep(); }

uint8_t* HalDisplay::getFrameBuffer() const { return einkDisplay.getFrameBuffer(); }

void HalDisplay::copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer) {
  einkDisplay.copyGrayscaleBuffers(lsbBuffer, msbBuffer);
}

void HalDisplay::displayGrayscaleBase(RefreshMode fallback, bool turnOffScreen) {
  // X3: a HALF fallback means the caller wants a clean base (e.g. the sleep
  // cover, a full-screen swap from arbitrary prior content). Without this, the
  // X3 grayscale base takes its gentle differential happy path and the prior
  // home/reader frame ghosts through the soft aa_pre_bw_mid waveform. Forcing a
  // resync makes displayGrayscaleBase clear first, matching displayBuffer(HALF).
  // The reader's FAST path is deliberately left on the differential path so
  // per-page grayscale stays cheap.
  if (gpio.deviceIsX3() && fallback == RefreshMode::HALF_REFRESH) {
    einkDisplay.requestResync(1);
  }

  einkDisplay.displayGrayscaleBase(convertRefreshMode(fallback), turnOffScreen);
}

void HalDisplay::preconditionGrayscale() { einkDisplay.preconditionGrayscale(); }

void HalDisplay::preconditionGrayscale(uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
  einkDisplay.preconditionGrayscale(x, y, w, h);
}

void HalDisplay::copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer) { einkDisplay.copyGrayscaleLsbBuffers(lsbBuffer); }

void HalDisplay::copyGrayscaleMsbBuffers(const uint8_t* msbBuffer) { einkDisplay.copyGrayscaleMsbBuffers(msbBuffer); }

void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* bwBuffer) { einkDisplay.cleanupGrayscaleBuffers(bwBuffer); }

void HalDisplay::displayGrayBuffer(bool turnOffScreen) { einkDisplay.displayGrayBuffer(turnOffScreen); }

void HalDisplay::writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* rows, uint16_t yStart, uint16_t numRows) {
  einkDisplay.writeGrayscalePlaneStrip(lsbPlane ? EInkDisplay::GRAY_PLANE_LSB : EInkDisplay::GRAY_PLANE_MSB, rows,
                                       yStart, numRows);
}

bool HalDisplay::supportsStripGrayscale() const { return einkDisplay.supportsStripGrayscale(); }

uint16_t HalDisplay::getDisplayWidth() const { return einkDisplay.getDisplayWidth(); }

uint16_t HalDisplay::getDisplayHeight() const { return einkDisplay.getDisplayHeight(); }

uint16_t HalDisplay::getDisplayWidthBytes() const { return einkDisplay.getDisplayWidthBytes(); }

uint32_t HalDisplay::getBufferSize() const { return einkDisplay.getBufferSize(); }
#endif
