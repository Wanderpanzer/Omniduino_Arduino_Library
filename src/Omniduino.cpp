#include "Omniduino.h"
#include <stdio.h>
#include <string.h>

Omniduino::Omniduino(Print &serialPort)
    : _serialPort(&serialPort),
      _sendMode(SendMode::Immediate),
      _queueCount(0),
      _commandIntervalMs(50),
      _blockingIntervalMs(500),
      _musicIntervalMs(900),
      _lastTxMillis(0),
      _nextDelayMs(0),
      _hasTransmitted(false),
      _lastSentMode(Mode::Manual),
      _requestedMode(Mode::Manual),
      _musicMayBePlaying(false),
      _urgentModePending(false),
      _urgentStopPending(false),
      _emergencyStopAfterMode(false) {
}

void Omniduino::begin() {
  _queueCount = 0;
  _lastTxMillis = 0;
  _nextDelayMs = 0;
  _hasTransmitted = false;
  _lastSentMode = Mode::Manual;
  _requestedMode = Mode::Manual;
  _musicMayBePlaying = false;
  _urgentModePending = false;
  _urgentStopPending = false;
  _emergencyStopAfterMode = false;
}

bool Omniduino::setSendMode(SendMode mode) {
  if (mode != SendMode::Immediate && mode != SendMode::Queued) {
    return false;
  }
  if (mode == _sendMode) {
    return true;
  }
  clearQueue();
  _sendMode = mode;
  return true;
}

Omniduino::SendMode Omniduino::getSendMode() const {
  return _sendMode;
}

bool Omniduino::setCommandInterval(uint16_t milliseconds) {
  if (milliseconds == 0) {
    return false;
  }
  _commandIntervalMs = milliseconds;
  return true;
}

bool Omniduino::setBlockingCommandInterval(uint16_t milliseconds) {
  if (milliseconds == 0) {
    return false;
  }
  _blockingIntervalMs = milliseconds;
  return true;
}

bool Omniduino::setMusicCommandInterval(uint16_t milliseconds) {
  if (milliseconds == 0) {
    return false;
  }
  _musicIntervalMs = milliseconds;
  return true;
}

uint16_t Omniduino::getCommandInterval() const {
  return _commandIntervalMs;
}

uint16_t Omniduino::getBlockingCommandInterval() const {
  return _blockingIntervalMs;
}

uint16_t Omniduino::getMusicCommandInterval() const {
  return _musicIntervalMs;
}

bool Omniduino::sendCommand(const char *command) {
  if (_serialPort == NULL || command == NULL) {
    return false;
  }
  const size_t length = strlen(command);
  const size_t written = _serialPort->write(
      reinterpret_cast<const uint8_t *>(command), length);
  return written == length;
}

// Remove all pending commands of the specified type from the queue.
void Omniduino::removePendingType(CommandType type) {
  uint8_t writeIndex = 0;
  for (uint8_t readIndex = 0; readIndex < _queueCount; ++readIndex) {
    if (_queue[readIndex].type != type) {
      if (writeIndex != readIndex) {
        _queue[writeIndex] = _queue[readIndex];
      }
      ++writeIndex;
    }
  }
  _queueCount = writeIndex;
}

// Add a command to the queue. 
// If replacePending is true, remove any existing unsent command of the same type first. Returns false if the queue is full or the command is invalid. 
// The command string must be null-terminated and fit within the fixed-size buffer. 
// The stateValue is used to track the last requested state for certain command types (e.g., Mode, Music) and is ignored for others.
bool Omniduino::enqueueCommand(const char *command, CommandType type,
                               int8_t stateValue, bool replacePending) {
  if (command == NULL) {
    return false;
  }

  //Latest-value controls (joystick, servo, RGB, music) replace their older unsent value. 
  //Remove then append so command ordering reflects the latest API call relative to other command types.
  if (replacePending) {
    removePendingType(type);
  }

  if (_queueCount >= QueueCapacity) {
    return false;
  }

  const size_t length = strlen(command);
  if (length == 0 || length >= sizeof(_queue[0].command)) {
    return false;
  }

  memcpy(_queue[_queueCount].command, command, length + 1);
  _queue[_queueCount].type = type;
  _queue[_queueCount].stateValue = stateValue;
  ++_queueCount;
  
  return true;
}

void Omniduino::removeQueueFront() {
  if (_queueCount == 0) {
    return;
  }
  for (uint8_t i = 1; i < _queueCount; ++i) {
    _queue[i - 1] = _queue[i];
  }
  --_queueCount;
}

// Submit a command for immediate transmission or queue it for later sending.
// If replacePending is true, remove any existing unsent command of the same type first. Returns false if the command cannot be sent or queued.
bool Omniduino::submitCommand(const char *command, CommandType type,
                              int8_t stateValue, bool replacePending) {
  if (emergencyPending()) {
    return false;
  }

  if (_sendMode == SendMode::Immediate) 
  {
    if (!sendCommand(command)) {
      return false;
    }
    const uint32_t now = millis();
    noteSuccessfulSend(type, stateValue, now);
    return true;
  }

  if (!enqueueCommand(command, type, stateValue, replacePending)) {
    return false;
  }

  if (type == CommandType::Mode) {
    _requestedMode = static_cast<Mode>(stateValue);
  }
  return true;
}

// Note the successful transmission of a command, updating the last sent mode, music state, and next delay based on the command type. 
// This is called after a command is successfully sent to the robot.
void Omniduino::noteSuccessfulSend(CommandType type, int8_t stateValue, uint32_t now) {
  _lastTxMillis = now;
  _hasTransmitted = true;

  if (type == CommandType::Mode && stateValue >= 0) {
    _lastSentMode = static_cast<Mode>(stateValue);
    if (_sendMode == SendMode::Immediate) {
      _requestedMode = _lastSentMode;
    }
  } else if (type == CommandType::Music && stateValue >= 0) {
    _musicMayBePlaying = (stateValue != static_cast<int8_t>(Music::Off));
  }

  _nextDelayMs = calculateNextDelay(type);
}

// Calculate the next delay based on the type of command just sent and the current state of the robot. 
// The next delay is used to determine when the next command can be sent in Queued mode. 
// The delay is the maximum of 
//the ordinary command interval, the blocking command interval (if the last command was a blocking command), and the music command interval (if music may be playing).
uint16_t Omniduino::calculateNextDelay(CommandType type) const {
  uint16_t delayMs = _commandIntervalMs;

  const bool blockingCommand =
      (type == CommandType::Mode || type == CommandType::Rgb ||
       type == CommandType::Buzzer);

  if (blockingCommand) {
    if (_blockingIntervalMs > delayMs) {
      delayMs = _blockingIntervalMs;
    }
  }

  if (type == CommandType::Music || _musicMayBePlaying) {
    // A blocking whistle followed by a music note can occur in the same loop.
    uint32_t musicDelay = _musicIntervalMs;
    if (blockingCommand) {
      musicDelay += _blockingIntervalMs;
    }
    if (musicDelay > 32767UL) {
      musicDelay = 32767UL; //Limit to 32 seconds to avoid overflow when adding to millis() and casting to uint16_t, or to avoid a very long block.
      //  The firmware's longest blocking note is ~400 ms, so this is a very generous limit.
    }
    if (musicDelay > delayMs) {
      delayMs = static_cast<uint16_t>(musicDelay);
    }
  }

  return delayMs;
}

bool Omniduino::intervalElapsed(uint32_t now, uint16_t interval) const {
  if (!_hasTransmitted) {
    return true;
  }
  return static_cast<uint32_t>(now - _lastTxMillis) >= interval;
}

bool Omniduino::emergencyPending() const {
  return _urgentModePending || _urgentStopPending;
}


// Service the transmitter. In Queued mode, sends at most one packet. Also services a pending emergency-stop sequence in either send mode. 
// Call frequently from loop(); this method never calls delay(). Returns true if a complete command packet was written during this call.
bool Omniduino::update() {
  const uint32_t now = millis();

  // Emergency packets bypass long operation/music delays, but never violate
  // the minimum inter-packet gap. The stop packet after Mode::Manual waits
  // the blocking-command interval because Mode handling calls whistle().
  if (_urgentModePending) 
  {
    if (!intervalElapsed(now, _commandIntervalMs)) {
      return false;
    }
    if (!sendCommand("$Mode,00#")) {
      _lastTxMillis = now;
      _hasTransmitted = true;
      return false;
    }
    _lastSentMode = Mode::Manual;
    _requestedMode = Mode::Manual;
    _urgentModePending = false;
    _emergencyStopAfterMode = true;
    _lastTxMillis = now;
    _hasTransmitted = true;
    _nextDelayMs = _blockingIntervalMs;
    return true;
  }

  if (_urgentStopPending) 
  {
    if (_emergencyStopAfterMode) {
      if (!intervalElapsed(now, _nextDelayMs)) {
        return false;
      }
    } else if (!intervalElapsed(now, _commandIntervalMs)) {
      return false;
    }

    if (!sendCommand("$X128,Y128#")) {
      _lastTxMillis = now;
      _hasTransmitted = true;
      return false;
    }
    _urgentStopPending = false;
    _emergencyStopAfterMode = false;
    _lastTxMillis = now;
    _hasTransmitted = true;
    _nextDelayMs = _commandIntervalMs;
    return true;
  }

  if (_sendMode != SendMode::Queued || _queueCount == 0) {
    return false;
  }

  if (!intervalElapsed(now, _nextDelayMs)) {
    return false;
  }

  const QueueItem item = _queue[0];
  if (!sendCommand(item.command)) {
    // Keep the packet at the head for a retry. A repeated '$' restarts the
    // receiver's frame parser if a previous write was partial.
    _lastTxMillis = now;
    _hasTransmitted = true;
    _nextDelayMs = _commandIntervalMs;
    return false;
  }

  removeQueueFront();
  noteSuccessfulSend(item.type, item.stateValue, now);
  return true;
}

void Omniduino::clearQueue() {
  _queueCount = 0;
  _urgentModePending = false;
  _urgentStopPending = false;
  _emergencyStopAfterMode = false;
  _requestedMode = _lastSentMode;
  _musicMayBePlaying = false;
}

uint8_t Omniduino::getQueueCount() const {
  return static_cast<uint8_t>(_queueCount +(_urgentModePending ? 1 : 0)+(_urgentStopPending ? 1 : 0));
}

uint8_t Omniduino::getQueueCapacity() const {
  return QueueCapacity;
}

bool Omniduino::isQueueFull() const {
  return _queueCount >= QueueCapacity;
}

bool Omniduino::isEmergencyStopPending() const {
  return emergencyPending();
}

// Discard pending commands and prioritize stopping the robot. 
// If the last successfully transmitted mode was autonomous, a Manual-mode command is sent first, followed by joystick center. 
// Call update() until isEmergencyStopPending() becomes false.
bool Omniduino::emergencyStop() {
  // Keep the last mode that was actually transmitted, not merely requested.
  // An unsent autonomous-mode command is discarded with the rest of the queue.
  const bool mustReturnToManual = (_lastSentMode != Mode::Manual);
  _queueCount = 0;
  _urgentModePending = mustReturnToManual;
  _urgentStopPending = true;
  _emergencyStopAfterMode = false;
  _requestedMode = Mode::Manual;

  _musicMayBePlaying = false;//

  return true;
}


bool Omniduino::spinLeft() {
  return submitCommand("$Spin,11#", CommandType::Spin);
}

bool Omniduino::spinRight() {
  return submitCommand("$Spin,21#", CommandType::Spin);
}

bool Omniduino::stopSpin() {
  return submitCommand("$Spin,00#", CommandType::Spin);
}

bool Omniduino::accelerate() {
  return submitCommand("$Speed,11#", CommandType::Normal);
}

bool Omniduino::decelerate() {
  return submitCommand("$Speed,21#", CommandType::Normal);
}

bool Omniduino::whistle() {
  _musicMayBePlaying = false;// 
  return submitCommand("$Buzzer,11#", CommandType::Buzzer);
}

bool Omniduino::setRgbEffect(RgbEffect effect) {
  const char *command = NULL;
  switch (effect) {
  case RgbEffect::Off:       command = "$RGB,00#"; break;
  case RgbEffect::Breathing: command = "$RGB,11#"; break;
  case RgbEffect::Marquee:   command = "$RGB,21#"; break;
  case RgbEffect::Water:     command = "$RGB,31#"; break;
  case RgbEffect::Colorful:  command = "$RGB,41#"; break;
  default: return false;
  }
  return submitCommand(command, CommandType::Rgb, -1, true);
}

bool Omniduino::setMusic(Music music) {
  const char *command = NULL;
  switch (music) {
  case Music::Off:            command = "$Music,00#"; break;
  case Music::Star:           command = "$Music,11#"; break;
  case Music::Bingo:          command = "$Music,21#"; break;
  case Music::MerryChristmas: command = "$Music,31#"; break;
  case Music::OdeToJoy:       command = "$Music,41#"; break;
  case Music::Birthday:       command = "$Music,51#"; break;
  default: return false;
  }
  return submitCommand(command, CommandType::Music,
                       static_cast<int8_t>(music), true);
}

bool Omniduino::setMode(Mode mode) {
  const char *command = NULL;
  switch (mode) {
  case Mode::Manual:      command = "$Mode,00#"; break;
  case Mode::Around:      command = "$Mode,11#"; break;
  case Mode::Avoid:       command = "$Mode,21#"; break;
  case Mode::Translation: command = "$Mode,31#"; break;
  default: return false;
  }
  const int8_t value = static_cast<int8_t>(mode);
  const bool accepted = submitCommand(command, CommandType::Mode, value);
  if (accepted && _sendMode == SendMode::Queued) {
    _requestedMode = mode;
  }
  return accepted;
}

bool Omniduino::setJoystick(int x, int y) {
  _musicMayBePlaying = false;//

  if (x < 0 || x > 255 || y < 0 || y > 255) {
    return false;
  }

  char command[16];
  const int length = snprintf(command, sizeof(command), "$X%03d,Y%03d#", x, y);
  if (length <= 0 || static_cast<size_t>(length) >= sizeof(command)) {
    return false;
  }
  return submitCommand(command, CommandType::Joystick, -1, true);
}

bool Omniduino::stop() {
  return setJoystick(128, 128);
}

bool Omniduino::setServoAngle(int degrees) {
  _musicMayBePlaying = false;//

  if (degrees < 0 || degrees > 180) {
    return false;
  }

  char command[16];
  const int length = snprintf(command, sizeof(command), "$Servo,%03d#", degrees);
  if (length <= 0 || static_cast<size_t>(length) >= sizeof(command)) {
    return false;
  }
  return submitCommand(command, CommandType::Servo, -1, true);
}
