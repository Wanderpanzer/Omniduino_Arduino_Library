#ifndef OMNIDUINO_H
#define OMNIDUINO_H

#include <Arduino.h>
#include <Print.h>
#include <stdint.h>

/**
 * @brief UART command sender for the Yahboom Omniduino robot car.
 *
 * The supplied Omniduino firmware receives commands at 9600 bps in the
 * "$...#" format. It does not send acknowledgements or telemetry.
 *
 * The serial object is configured by the sketch. HardwareSerial, SoftwareSerial,
 * and other Arduino Print-compatible ports can be used.
 *
 * The default mode is Immediate. Queued mode is recommended for normal operation; 
 * call update() frequently from loop() to transmit at most one packet per call.
 */
class Omniduino {
public:
  enum class RgbEffect : uint8_t {
    Off = 0,
    Breathing = 1,
    Marquee = 2,
    Water = 3,
    Colorful = 4
  };

  enum class Music : uint8_t {
    Off = 0,
    Star = 1,
    Bingo = 2,
    MerryChristmas = 3,
    OdeToJoy = 4,
    Birthday = 5
  };

  enum class Mode : uint8_t {
    Manual = 0,
    Around = 1,
    Avoid = 2,
    Translation = 3
  };

  enum class SendMode : uint8_t {
    Immediate = 0, // Send in each public API call; caller manages timing.
    Queued = 1     // Queue commands; update() sends at most one command.
  };

  // Fixed-size queue: no heap allocation and suitable for small AVR boards.
  enum : uint8_t { QueueCapacity = 16 };

  explicit Omniduino(Print &serialPort);

  /**
   * @brief Reset local queue/timing state. Does not configure the UART.
   * Call the UART's begin(9600) in the sketch before using the library.
   */
  void begin();

  /** Select Immediate or Queued operation. Pending normal commands are cleared. */
  bool setSendMode(SendMode mode);
  SendMode getSendMode() const;

  /**
   * @brief Minimum gap between ordinary packets in Queued mode.
   * Default: 50 ms. A value of 0 is rejected.
   */
  bool setCommandInterval(uint16_t milliseconds);

  /**
   * @brief Gap after commands that block the supplied firmware (Mode, RGB,
   * and Buzzer). Default: 500 ms; firmware whistle() itself blocks ~400 ms.
   */
  bool setBlockingCommandInterval(uint16_t milliseconds);

  /**
   * @brief Gap used for Music commands and while music may be playing.
   * Default: 900 ms to cover the longest blocking note in the supplied code.
   */
  bool setMusicCommandInterval(uint16_t milliseconds);

  uint16_t getCommandInterval() const;
  uint16_t getBlockingCommandInterval() const;
  uint16_t getMusicCommandInterval() const;

  /**
   * @brief Service the transmitter. In Queued mode, sends at most one packet.
   * Also services a pending emergency-stop sequence in either send mode.
   * Call frequently from loop(); this method never calls delay().
   * @return true if a complete command packet was written during this call.
   */
  bool update();

  /** Clear all waiting normal and emergency commands. */
  void clearQueue();
  uint8_t getQueueCount() const;
  uint8_t getQueueCapacity() const;
  bool isQueueFull() const;
  bool isEmergencyStopPending() const;

  /**
   * @brief Discard pending commands and prioritize stopping the robot.
   * If the last successfully transmitted mode was autonomous, a Manual-mode
   * command is sent first, followed by joystick center. Call update() until
   * isEmergencyStopPending() becomes false.
   *
   * This is a software command, not a certified safety function. The protocol
   * has no acknowledgement and cannot confirm that the robot has stopped.
   */
  bool emergencyStop();

  // Rotation commands.
  bool spinLeft();
  bool spinRight();
  bool stopSpin();

  // Firmware changes speed by 10 per command (initial 40, min 30, max 60).
  bool accelerate();
  bool decelerate();

  // Other controls.
  bool whistle();
  bool setRgbEffect(RgbEffect effect);
  bool setMusic(Music music);
  bool setMode(Mode mode);

  /** Set joystick coordinates, each axis 0..255. */
  bool setJoystick(int x, int y);

  /** Center joystick at (128,128); also clears the firmware spin state. */
  bool stop();

  /** Set servo slider angle, 0..180 degrees. */
  bool setServoAngle(int degrees);

private:
  enum class CommandType : uint8_t {
    Normal,
    Joystick,
    Servo,
    Rgb,
    Music,
    Mode,
    Buzzer,
    Spin
  };

  struct QueueItem {
    char command[16];
    CommandType type;
    int8_t stateValue;
  };

  Print *_serialPort;
  SendMode _sendMode;

  QueueItem _queue[QueueCapacity];
  uint8_t _queueCount;
 
  uint16_t _commandIntervalMs;
  uint16_t _blockingIntervalMs;
  uint16_t _musicIntervalMs;

  uint32_t _lastTxMillis;
  uint16_t _nextDelayMs;
  bool _hasTransmitted;

  Mode _lastSentMode;
  Mode _requestedMode;
  bool _musicMayBePlaying; // true if the last successfully transmitted command was a music note that may still be playing

  bool _urgentModePending; // true if a Manual-mode command is pending for emergency stop
  bool _urgentStopPending; // true if a joystick stop command is pending for emergency stop
  bool _emergencyStopAfterMode; // true if the emergency stop sequence is waiting for the Mode command to complete

  bool sendCommand(const char *command);
  bool submitCommand(const char *command, CommandType type,
                     int8_t stateValue = -1, bool replacePending = false);
  bool enqueueCommand(const char *command, CommandType type,
                      int8_t stateValue, bool replacePending);
  void removePendingType(CommandType type);
  void removeQueueFront();
  void noteSuccessfulSend(CommandType type, int8_t stateValue, uint32_t now);
  uint16_t calculateNextDelay(CommandType type) const;
  bool intervalElapsed(uint32_t now, uint16_t interval) const;
  bool emergencyPending() const;
};

#endif // OMNIDUINO_H
