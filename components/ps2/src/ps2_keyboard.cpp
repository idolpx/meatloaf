#include "ps2_device.h"
#include "ps2_keyboard.h"
#include "esp_log.h"
#include <stack>

namespace ps2dev
{
//
// PS2 Keyboard
//


// A8: retry a byte for a BOUNDED time.  These were `while (write(x) != 0)
// vTaskDelay(1);` -- and write() returns -1 whenever the bus is not IDLE, so
// a host holding CLK low spun forever at priority 10 WITH THE BUS MUTEX HELD,
// which also made end() unable to ever complete.  20 attempts x 1 tick is a
// 200ms ceiling per byte.  vTaskDelay(1) is written literally: pdMS_TO_TICKS(1)
// is 0 at CONFIG_FREERTOS_HZ=100, which is the very no-op this replaces.
static int write_retry(PS2Device *dev, uint8_t value, int attempts = 20)
{
  for (int i = 0; i < attempts; i++)
  {
    if (dev->write(value) == 0)
      return 0;
    vTaskDelay(1);
  }
  return -1;
}

void _taskfn_process_host_request(void *arg)
{
  PS2Device *ps2dev = (PS2Device *)arg;
  gpio_intr_enable(ps2dev->clkPin());

  while (ps2dev->running())
  {
    // Blocks indefinitely.  NOTHING polls the PS/2 lines: the ISR fires only
    // when the host actually pulls DATA low, and end() wakes this task with
    // xTaskNotifyGive after clearing _running.
    if (ulTaskNotifyTake(pdTRUE, portMAX_DELAY) == 0)
      continue;

    xSemaphoreTake(ps2dev->get_bus_mutex_handle(), portMAX_DELAY);
    if (ps2dev->get_bus_state() == PS2Device::BusState::HOST_REQUEST_TO_SEND)
    {
      uint8_t host_cmd;
      int r = ps2dev->read(&host_cmd);
      if (r == 0)
        ps2dev->reply_to_host(host_cmd);
      else if (r == -2)
        // A5: parity error -- ask the host to resend.  write_wait_idle(),
        // not write(): a parity error is exactly when the bus is marginal,
        // and plain write() silently drops the byte if it finds the bus
        // not IDLE -- which would re-create the silent loss A5 exists to
        // eliminate.
        ps2dev->write_wait_idle(0xFE);
    }
    xSemaphoreGive(ps2dev->get_bus_mutex_handle());
  }

  ps2dev->clearTaskHandle(ps2dev->hostRequestTaskSlot());
  vTaskDelete(NULL);
}
void _taskfn_send_packet(void *arg)
{
  PS2Device *ps2dev = (PS2Device *)arg;
  while (ps2dev->running())
  {
    PS2Packet packet;
    // Blocking receive.  The 250 ms bound is ONLY so end() can retire this
    // task without pushing a sentinel packet (which could find the queue
    // full).  It is not a poll of the bus -- nothing here polls the bus.
    if (xQueueReceive(ps2dev->get_packet_queue_handle(), &packet,
                      pdMS_TO_TICKS(250)) == pdTRUE)
    {
      xSemaphoreTake(ps2dev->get_bus_mutex_handle(), portMAX_DELAY);
      for (int i = 0; i < packet.len; i++)
      {
        // Previously discarded: a bus that never goes IDLE (or a parity/ack
        // mismatch) failed here on every byte with nothing surfaced to the
        // caller -- keydown()/keyup() had already returned success at the
        // enqueue step, so `ps2 type` reported OK while nothing reached
        // the wire.
        int wr = ps2dev->write_wait_idle(packet.data[i]);
        if (wr != 0)
          ESP_LOGW("ps2", "write_wait_idle failed byte[0x%02X] idx[%d/%d] clk[%d] data[%d]",
                    packet.data[i], i, packet.len,
                    gpio_get_level(ps2dev->clkPin()), gpio_get_level(ps2dev->dataPin()));
        // KeyboardTwister's DTV-facing sender waits 15 ms after every
        // scancode byte. The DTV misses the spec's much shorter 500 us gap.
        vTaskDelay(pdMS_TO_TICKS(15));
      }
      xSemaphoreGive(ps2dev->get_bus_mutex_handle());
    }
  }
  // Reached only outside the critical section, so the mutex is never orphaned.
  ps2dev->clearTaskHandle(ps2dev->sendTaskSlot());
  vTaskDelete(NULL);
}

PS2Keyboard::PS2Keyboard(gpio_num_t clk, gpio_num_t data) : PS2Device(clk, data) {

}

void PS2Keyboard::begin()
{
  PS2Device::begin();

  // _task_process_host_request is volatile (ps2_clk_isr reads it from ISR
  // context); FreeRTOS's API takes a plain TaskHandle_t*, and this single
  // store -- before the task exists to race with -- is otherwise an
  // ordinary write, so stripping volatile here is safe.
  xTaskCreatePinnedToCore(_taskfn_process_host_request, "process_host_request", 4096, this, _config_task_priority,
                           const_cast<TaskHandle_t *>(&_task_process_host_request), DEFAULT_TASK_CORE);
  xTaskCreatePinnedToCore(_taskfn_send_packet, "send_packet", 4096, this, _config_task_priority - 1, &_task_send_packet, DEFAULT_TASK_CORE);

  xSemaphoreTake(_mutex_bus, portMAX_DELAY);
  ESP_LOGI("ps2", "begin: mutex acquired, starting BAT");
  esp_rom_delay_us(BYTE_INTERVAL_MICROS);
  vTaskDelay(pdMS_TO_TICKS(200));
  int bat_result = write(0xAA);
  if (bat_result == 0)
    ESP_LOGI("ps2", "sent BAT 0xAA");
  else
    ESP_LOGW("ps2", "BAT 0xAA failed clk[%d] data[%d]",
             gpio_get_level(clkPin()), gpio_get_level(dataPin()));
  xSemaphoreGive(_mutex_bus);
}
void PS2Keyboard::end()
{
  PS2Device::end();
}
bool PS2Keyboard::data_reporting_enabled() { return _data_reporting_enabled; }
bool PS2Keyboard::is_scroll_lock_led_on() { return _led_scroll_lock; }
bool PS2Keyboard::is_num_lock_led_on() { return _led_num_lock; }
bool PS2Keyboard::is_caps_lock_led_on() { return _led_caps_lock; }
int PS2Keyboard::reply_to_host(uint8_t host_cmd)
{
  uint8_t val;
  switch ((Command)host_cmd)
  {
  case Command::RESET: // reset
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Reset command received");
#endif // _ps2dev_DEBUG_
     // the while loop lets us wait for the host to be ready
    _data_reporting_enabled = false;
    ack(); // ack() provides delay, some systems need it
    // Unlike the other four sites, a failed BAT does NOT return early: doing
    // so would skip the line below and leave _data_reporting_enabled false,
    // which makes keydown/keyup silently no-op (they return 0) -- a keyboard
    // permanently mute until the host happens to send another RESET.  Better
    // to report the failure and stay usable.
    if (write_retry(this, (uint8_t)Command::BAT_SUCCESS) != 0)
      ESP_LOGE("ps2", "BAT_SUCCESS not delivered; host may not see us as ready");
    _data_reporting_enabled = true; // some systems don't enable data reporting after issuing a RESET command, so we do it by default
    break;
  case Command::RESEND: // resend
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Resend command received");
#endif // _ps2dev_DEBUG_
    ack();
    break;
  case Command::SET_DEFAULTS: // set defaults
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Set defaults command received");
#endif // _ps2dev_DEBUG_
     // enter stream mode
    ack();
    break;
  case Command::DISABLE_DATA_REPORTING: // disable data reporting
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Disable data reporting command received");
#endif // _ps2dev_DEBUG_
    _data_reporting_enabled = false;
    ack();
    break;
  case Command::ENABLE_DATA_REPORTING: // enable data reporting
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Enable data reporting command received");
#endif // _ps2dev_DEBUG_
    _data_reporting_enabled = true;
    ack();
    break;
  case Command::SET_TYPEMATIC_RATE: // set typematic rate
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Set typematic rate command received");
#endif // _ps2dev_DEBUG_
    ack();
    if (!read(&val))
      ack(); // do nothing with the rate
    break;
  case Command::GET_DEVICE_ID: // get device id
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Get device id command received");
#endif // _ps2dev_DEBUG_
    ack();
    if (write_retry(this, (uint8_t)(0xAB)) != 0)
      return -1;
    if (write_retry(this, (uint8_t)(0x83)) != 0)
      return -1;
    break;
  case Command::SET_SCAN_CODE_SET: // set scan code set
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Set scan code set command received");
#endif // _ps2dev_DEBUG_
    ack();
    if (!read(&val))
      ack(); // do nothing with the rate
    break;
  case Command::ECHO: // echo
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Echo command received");
#endif // _ps2dev_DEBUG_
    esp_rom_delay_us(BYTE_INTERVAL_MICROS);
    write(0xEE);
    esp_rom_delay_us(BYTE_INTERVAL_MICROS);
    break;
  case Command::SET_RESET_LEDS: // set/reset LEDs
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Set/reset LEDs command received");
#endif // _ps2dev_DEBUG_
    esp_rom_delay_us(BYTE_INTERVAL_MICROS);
    if (write_retry(this, (uint8_t)(0xFA)) != 0)
      return -1;
    esp_rom_delay_us(BYTE_INTERVAL_MICROS);
    if (!read(&val, 10))
    {
      esp_rom_delay_us(BYTE_INTERVAL_MICROS);
      if (write_retry(this, (uint8_t)(0xFA)) != 0)
        return -1;
      esp_rom_delay_us(BYTE_INTERVAL_MICROS);
      _led_scroll_lock = ((val & 1) != 0);
      _led_num_lock = ((val & 2) != 0);
      _led_caps_lock = ((val & 4) != 0);
    }
    return 1;
    break;
  default:
    ack();
#if defined(_ps2dev_DEBUG_)
    printf("PS2Keyboard::reply_to_host: Unknown command received: %x", host_cmd);
    //_ps2dev_DEBUG_.println(host_cmd, HEX);
#endif // _ps2dev_DEBUG_
    break;
  }

  return 0;
}
int PS2Keyboard::keydown(scancodes::Key key)
{
  if (!_data_reporting_enabled)
    return 0;                 // host asked us to be quiet; not a failure
  PS2Packet packet;
  packet.len = scancodes::MAKE_CODES_LEN[key];
  for (uint8_t i = 0; i < packet.len; i++)
  {
    packet.data[i] = scancodes::MAKE_CODES[key][i];
  }
  return send_packet(&packet);
}
int PS2Keyboard::keyup(scancodes::Key key)
{
  if (!_data_reporting_enabled)
    return 0;                 // host asked us to be quiet; not a failure
  PS2Packet packet;
  packet.len = scancodes::BREAK_CODES_LEN[key];
  for (uint8_t i = 0; i < packet.len; i++)
  {
    packet.data[i] = scancodes::BREAK_CODES[key][i];
  }
  return send_packet(&packet);
}
int PS2Keyboard::type(scancodes::Key key)
{
  int result = 0;
  if (keydown(key) != 0) result = -1;
  vTaskDelay(pdMS_TO_TICKS(10));
  if (keyup(key) != 0) result = -1;
  return result;
}
int PS2Keyboard::type(std::initializer_list<scancodes::Key> keys)
{
  int result = 0;
  std::stack<scancodes::Key> stack;
  for (auto key : keys)
  {
    if (keydown(key) != 0) result = -1;
    stack.push(key);
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  while (!stack.empty())
  {
    if (keyup(stack.top()) != 0) result = -1;
    stack.pop();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return result;
}
int PS2Keyboard::type(const char *str)
{
  struct CharKey { uint8_t key; uint8_t shift; };
  static const CharKey kCharMap[] = {
    {scancodes::K_SPACE, 0}, // 0x20 ' '
    {scancodes::K_1, 1}, // 0x21 '!'
    {scancodes::K_QUOTE, 1}, // 0x22 '"'
    {scancodes::K_3, 1}, // 0x23 '#'
    {scancodes::K_4, 1}, // 0x24 '$'
    {0xFF, 0}, // 0x25 '%'
    {scancodes::K_7, 1}, // 0x26 '&'
    {scancodes::K_QUOTE, 0}, // 0x27 "'"
    {scancodes::K_9, 1}, // 0x28 '('
    {scancodes::K_0, 1}, // 0x29 ')'
    {scancodes::K_8, 1}, // 0x2A '*'
    {scancodes::K_EQUALS, 1}, // 0x2B '+'
    {scancodes::K_COMMA, 0}, // 0x2C ','
    {scancodes::K_MINUS, 0}, // 0x2D '-'
    {scancodes::K_PERIOD, 0}, // 0x2E '.'
    {scancodes::K_SLASH, 0}, // 0x2F '/'
    {scancodes::K_0, 0}, // 0x30 '0'
    {scancodes::K_1, 0}, // 0x31 '1'
    {scancodes::K_2, 0}, // 0x32 '2'
    {scancodes::K_3, 0}, // 0x33 '3'
    {scancodes::K_4, 0}, // 0x34 '4'
    {scancodes::K_5, 0}, // 0x35 '5'
    {scancodes::K_6, 0}, // 0x36 '6'
    {scancodes::K_7, 0}, // 0x37 '7'
    {scancodes::K_8, 0}, // 0x38 '8'
    {scancodes::K_9, 0}, // 0x39 '9'
    {scancodes::K_SEMICOLON, 1}, // 0x3A ':'
    {scancodes::K_SEMICOLON, 0}, // 0x3B ';'
    {scancodes::K_COMMA, 1}, // 0x3C '<'
    {scancodes::K_EQUALS, 0}, // 0x3D '='
    {scancodes::K_PERIOD, 1}, // 0x3E '>'
    {scancodes::K_SLASH, 1}, // 0x3F '?'
    {scancodes::K_2, 1}, // 0x40 '@'
    {scancodes::K_A, 1}, // 0x41 'A'
    {scancodes::K_B, 1}, // 0x42 'B'
    {scancodes::K_C, 1}, // 0x43 'C'
    {scancodes::K_D, 1}, // 0x44 'D'
    {scancodes::K_E, 1}, // 0x45 'E'
    {scancodes::K_F, 1}, // 0x46 'F'
    {scancodes::K_G, 1}, // 0x47 'G'
    {scancodes::K_H, 1}, // 0x48 'H'
    {scancodes::K_I, 1}, // 0x49 'I'
    {scancodes::K_J, 1}, // 0x4A 'J'
    {scancodes::K_K, 1}, // 0x4B 'K'
    {scancodes::K_L, 1}, // 0x4C 'L'
    {scancodes::K_M, 1}, // 0x4D 'M'
    {scancodes::K_N, 1}, // 0x4E 'N'
    {scancodes::K_O, 1}, // 0x4F 'O'
    {scancodes::K_P, 1}, // 0x50 'P'
    {scancodes::K_Q, 1}, // 0x51 'Q'
    {scancodes::K_R, 1}, // 0x52 'R'
    {scancodes::K_S, 1}, // 0x53 'S'
    {scancodes::K_T, 1}, // 0x54 'T'
    {scancodes::K_U, 1}, // 0x55 'U'
    {scancodes::K_V, 1}, // 0x56 'V'
    {scancodes::K_W, 1}, // 0x57 'W'
    {scancodes::K_X, 1}, // 0x58 'X'
    {scancodes::K_Y, 1}, // 0x59 'Y'
    {scancodes::K_Z, 1}, // 0x5A 'Z'
    {scancodes::K_LEFTBRACKET, 0}, // 0x5B '['
    {scancodes::K_BACKSLASH, 0}, // 0x5C '\\'
    {scancodes::K_RIGHTBRACKET, 0}, // 0x5D ']'
    {scancodes::K_6, 1}, // 0x5E '^'
    {scancodes::K_MINUS, 1}, // 0x5F '_'
    {scancodes::K_BACKQUOTE, 0}, // 0x60 '`'
    {scancodes::K_A, 0}, // 0x61 'a'
    {scancodes::K_B, 0}, // 0x62 'b'
    {scancodes::K_C, 0}, // 0x63 'c'
    {scancodes::K_D, 0}, // 0x64 'd'
    {scancodes::K_E, 0}, // 0x65 'e'
    {scancodes::K_F, 0}, // 0x66 'f'
    {scancodes::K_G, 0}, // 0x67 'g'
    {scancodes::K_H, 0}, // 0x68 'h'
    {scancodes::K_I, 0}, // 0x69 'i'
    {scancodes::K_J, 0}, // 0x6A 'j'
    {scancodes::K_K, 0}, // 0x6B 'k'
    {scancodes::K_L, 0}, // 0x6C 'l'
    {scancodes::K_M, 0}, // 0x6D 'm'
    {scancodes::K_N, 0}, // 0x6E 'n'
    {scancodes::K_O, 0}, // 0x6F 'o'
    {scancodes::K_P, 0}, // 0x70 'p'
    {scancodes::K_Q, 0}, // 0x71 'q'
    {scancodes::K_R, 0}, // 0x72 'r'
    {scancodes::K_S, 0}, // 0x73 's'
    {scancodes::K_T, 0}, // 0x74 't'
    {scancodes::K_U, 0}, // 0x75 'u'
    {scancodes::K_V, 0}, // 0x76 'v'
    {scancodes::K_W, 0}, // 0x77 'w'
    {scancodes::K_X, 0}, // 0x78 'x'
    {scancodes::K_Y, 0}, // 0x79 'y'
    {scancodes::K_Z, 0}, // 0x7A 'z'
    {0xFF, 0}, // 0x7B '{'
    {0xFF, 0}, // 0x7C '|'
    {0xFF, 0}, // 0x7D '}'
    {0xFF, 0}, // 0x7E '~'
  };
  int result = 0;
  size_t i = 0;
  while (str[i] != '\0')
  {
    unsigned char c = (unsigned char)str[i];
    scancodes::Key key;
    bool shift = false;
    switch (c)
    {
    case '\b':
      key = scancodes::Key::K_BACKSPACE;
      break;
    case '\t':
      key = scancodes::Key::K_TAB;
      break;
    case '\r':
    case '\n':
      key = scancodes::Key::K_RETURN;
      break;
    default:
    {
      if (c < 0x20 || c > 0x7E || kCharMap[c - 0x20].key == 0xFF)
      {
        i++;
        continue;
      }
      key = (scancodes::Key)kCharMap[c - 0x20].key;
      shift = kCharMap[c - 0x20].shift != 0;
      break;
    }
    }
    if (shift)
    {
      if (keydown(scancodes::Key::K_LSHIFT) != 0) result = -1;
      vTaskDelay(pdMS_TO_TICKS(10));
      if (type(key) != 0) result = -1;
      vTaskDelay(pdMS_TO_TICKS(10));
      if (keyup(scancodes::Key::K_LSHIFT) != 0) result = -1;
    }
    else
    {
      if (type(key) != 0) result = -1;
    }
    i++;
  }
  return result;
}

void PS2Keyboard::keyHid_send(uint8_t btkey, bool keyDown)
{
  scancodes::Key key;
  switch (btkey)
  {
  case 0x04:
    key = scancodes::Key::K_A;
    break;
  case 0x05:
    key = scancodes::Key::K_B;
    break;
  case 0x06:
    key = scancodes::Key::K_C;
    break;
  case 0x07:
    key = scancodes::Key::K_D;
    break;
  case 0x08:
    key = scancodes::Key::K_E;
    break;
  case 0x09:
    key = scancodes::Key::K_F;
    break;
  case 0x0A:
    key = scancodes::Key::K_G;
    break;
  case 0x0B:
    key = scancodes::Key::K_H;
    break;
  case 0x0C:
    key = scancodes::Key::K_I;
    break;
  case 0x0D:
    key = scancodes::Key::K_J;
    break;
  case 0x0E:
    key = scancodes::Key::K_K;
    break;
  case 0x0F:
    key = scancodes::Key::K_L;
    break;
  case 0x10:
    key = scancodes::Key::K_M;
    break;
  case 0x11:
    key = scancodes::Key::K_N;
    break;
  case 0x12:
    key = scancodes::Key::K_O;
    break;
  case 0x13:
    key = scancodes::Key::K_P;
    break;
  case 0x14:
    key = scancodes::Key::K_Q;
    break;
  case 0x15:
    key = scancodes::Key::K_R;
    break;
  case 0x16:
    key = scancodes::Key::K_S;
    break;
  case 0x17:
    key = scancodes::Key::K_T;
    break;
  case 0x18:
    key = scancodes::Key::K_U;
    break;
  case 0x19:
    key = scancodes::Key::K_V;
    break;
  case 0x1A:
    key = scancodes::Key::K_W;
    break;
  case 0x1B:
    key = scancodes::Key::K_X;
    break;
  case 0x1C:
    key = scancodes::Key::K_Y;
    break;
  case 0x1D:
    key = scancodes::Key::K_Z;
    break;
  case 0x1E:
    key = scancodes::Key::K_1;
    break;
  case 0x1F:
    key = scancodes::Key::K_2;
    break;
  case 0x20:
    key = scancodes::Key::K_3;
    break;
  case 0x21:
    key = scancodes::Key::K_4;
    break;
  case 0x22:
    key = scancodes::Key::K_5;
    break;
  case 0x23:
    key = scancodes::Key::K_6;
    break;
  case 0x24:
    key = scancodes::Key::K_7;
    break;
  case 0x25:
    key = scancodes::Key::K_8;
    break;
  case 0x26:
    key = scancodes::Key::K_9;
    break;
  case 0x27:
    key = scancodes::Key::K_0;
    break;
  case 0x28:
    key = scancodes::Key::K_RETURN;
    break;
  case 0x29:
    key = scancodes::Key::K_ESCAPE;
    break;
  case 0x2A:
    key = scancodes::Key::K_BACKSPACE;
    break;
  case 0x2B:
    key = scancodes::Key::K_TAB;
    break;
  case 0x2C:
    key = scancodes::Key::K_SPACE;
    break;
  case 0x2D:
    key = scancodes::Key::K_MINUS;
    break;
  case 0x2E:
    key = scancodes::Key::K_EQUALS;
    break;
  case 0x2F:
    key = scancodes::Key::K_LEFTBRACKET;
    break;
  case 0x30:
    key = scancodes::Key::K_RIGHTBRACKET;
    break;
  case 0x31:
    key = scancodes::Key::K_BACKSLASH;
    break;
  case 0x33:
    key = scancodes::Key::K_SEMICOLON;
    break;
  case 0x34:
    key = scancodes::Key::K_QUOTE;
    break;
  case 0x35:
    key = scancodes::Key::K_BACKQUOTE;
    break;
  case 0x36:
    key = scancodes::Key::K_COMMA;
    break;
  case 0x37:
    key = scancodes::Key::K_PERIOD;
    break;
  case 0x38:
    key = scancodes::Key::K_SLASH;
    break;
  case 0x39:
    key = scancodes::Key::K_CAPSLOCK;
    break;
  case 0x3A:
    key = scancodes::Key::K_F1;
    break;
  case 0x3B:
    key = scancodes::Key::K_F2;
    break;
  case 0x3C:
    key = scancodes::Key::K_F3;
    break;
  case 0x3D:
    key = scancodes::Key::K_F4;
    break;
  case 0x3E:
    key = scancodes::Key::K_F5;
    break;
  case 0x3F:
    key = scancodes::Key::K_F6;
    break;
  case 0x40:
    key = scancodes::Key::K_F7;
    break;
  case 0x41:
    key = scancodes::Key::K_F8;
    break;
  case 0x42:
    key = scancodes::Key::K_F9;
    break;
  case 0x43:
    key = scancodes::Key::K_F10;
    break;
  case 0x44:
    key = scancodes::Key::K_F11;
    break;
  case 0x45:
    key = scancodes::Key::K_F12;
    break;
  case 0x46:
    key = scancodes::Key::K_PRINT;
    break;
  case 0x47:
    key = scancodes::Key::K_SCROLLOCK;
    break;
  case 0x48:
    key = scancodes::Key::K_PAUSE;
    break;
  case 0x49:
    key = scancodes::Key::K_INSERT;
    break;
  case 0x4A:
    key = scancodes::Key::K_HOME;
    break;
  case 0x4B:
    key = scancodes::Key::K_PAGEUP;
    break;
  case 0x4C:
    key = scancodes::Key::K_DELETE;
    break;
  case 0x4D:
    key = scancodes::Key::K_END;
    break;
  case 0x4E:
    key = scancodes::Key::K_PAGEDOWN;
    break;
  case 0x4F:
    key = scancodes::Key::K_RIGHT;
    break;
  case 0x50:
    key = scancodes::Key::K_LEFT;
    break;
  case 0x51:
    key = scancodes::Key::K_DOWN;
    break;
  case 0x52:
    key = scancodes::Key::K_UP;
    break;
  case 0x53:
    key = scancodes::Key::K_NUMLOCK;
    break;
  case 0x54:
    key = scancodes::Key::K_KP_DIVIDE;
    break;
  case 0x55:
    key = scancodes::Key::K_KP_MULTIPLY;
    break;
  case 0x56:
    key = scancodes::Key::K_KP_MINUS;
    break;
  case 0x57:
    key = scancodes::Key::K_KP_PLUS;
    break;
  case 0x58:
    key = scancodes::Key::K_KP_ENTER;
    break;
  case 0x59:
    key = scancodes::Key::K_KP1;
    break;
  case 0x5A:
    key = scancodes::Key::K_KP2;
    break;
  case 0x5B:
    key = scancodes::Key::K_KP3;
    break;
  case 0x5C:
    key = scancodes::Key::K_KP4;
    break;
  case 0x5D:
    key = scancodes::Key::K_KP5;
    break;
  case 0x5E:
    key = scancodes::Key::K_KP6;
    break;
  case 0x5F:
    key = scancodes::Key::K_KP7;
    break;
  case 0x60:
    key = scancodes::Key::K_KP8;
    break;
  case 0x61:
    key = scancodes::Key::K_KP9;
    break;
  case 0x62:
    key = scancodes::Key::K_KP0;
    break;
  case 0x63:
    key = scancodes::Key::K_KP_PERIOD;
    break;
  case 0x65:
    key = scancodes::Key::K_MENU;
    break;
  case 0x66:
    key = scancodes::Key::K_ACPI_POWER;
    break;
  case 0x74:
    key = scancodes::Key::K_MEDIA_PLAY_PAUSE;
    break;
  case 0x78:
    key = scancodes::Key::K_MEDIA_STOP;
    break;
  case 0x7F:
    key = scancodes::Key::K_MEDIA_MUTE;
    break;
  case 0x80:
    key = scancodes::Key::K_MEDIA_VOLUME_UP;
    break;
  case 0x81:
    key = scancodes::Key::K_MEDIA_VOLUME_DOWN;
    break;
  case 0xE0:
    key = scancodes::Key::K_LCTRL;
    break;
  case 0xE1:
    key = scancodes::Key::K_LSHIFT;
    break;
  case 0xE2:
    key = scancodes::Key::K_LALT;
    break;
  case 0xE3:
    key = scancodes::Key::K_LSUPER;
    break;
  case 0xE4:
    key = scancodes::Key::K_RCTRL;
    break;
  case 0xE5:
    key = scancodes::Key::K_RSHIFT;
    break;
  case 0xE6:
    key = scancodes::Key::K_RALT;
    break;
  case 0xE7:
    key = scancodes::Key::K_RSUPER;
    break;

  default:
    return;
    break;
  }

  if (keyDown)
    keydown(key);
  else
    keyup(key);
}

void PS2Keyboard::keyHid_send_CCONTROL(uint16_t btkey, bool keyDown)
{
  scancodes::Key key;
  switch (btkey)
  {
  case 0xCD:
    key = scancodes::Key::K_MEDIA_PLAY_PAUSE;
    break;
  case 0xE9:
    key = scancodes::Key::K_MEDIA_VOLUME_UP;
    break;
  case 0xEA:
    key = scancodes::Key::K_MEDIA_VOLUME_DOWN;
    break;
  case 0xB6:
    key = scancodes::Key::K_MEDIA_PREV_TRACK;
    break;
  case 0xB5:
    key = scancodes::Key::K_MEDIA_NEXT_TRACK;
    break;
  case 0x183:
    key = scancodes::Key::K_MEDIA_MEDIA_SELECT;
    break;
  case 0x18A:
    key = scancodes::Key::K_MEDIA_EMAIL;
    break;
  case 0xE2:
    key = scancodes::Key::K_MEDIA_MUTE;
    break;
  case 0x221:
    key = scancodes::Key::K_MEDIA_WWW_SEARCH;
    break;
  case 0x223:
    key = scancodes::Key::K_HOME;
    break;
  case 0x196:
    key = scancodes::Key::K_MEDIA_WWW_HOME;
    break;
  case 0x224:
    key = scancodes::Key::K_MEDIA_WWW_BACK;
    break;

  default:
    return;
    break;
  }

  if (keyDown)
    keydown(key);
  else
    keyup(key);
}

} // namespace ps2dev