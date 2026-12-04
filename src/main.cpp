/*
  Teensy 4.1 + Audio Shield Rev D
  Teensy Voice Modulator v1

  INPUT:
    Wireless receiver -> LINE IN

  OUTPUT:
    Audio Shield headphone jack -> powered speakers
*/

#include <Arduino.h>
#include <Audio.h>
#include <Wire.h>
#include <SPI.h>
#include <HandleSBUS.h>

// Set ONE of these to 1 to select the droid voice type. The other must be 0.
#define DROID_B3NT 0
#define DROID_B2EMO 1

// Enable B2EMO Tool Spinner PWM Output
#define DROID_B2EMO_TOOL_SPINNER 1
#if DROID_B2EMO_TOOL_SPINNER == 1
  #include <ToolSpinner.h>
#endif

// SBUS Channels and Threholds
#define SBUS_PIN 34 // Teensy 4.1 Serial8 RX pin for SBUS input - this needs to match SBUS_RX_PIN in HandleSBUS.h
#define PUSH_TO_TALK_CHANNEL 20 // 0-indexed, channels 0-23 ; Channel 20 is Channel 21 on the controller
#define PUSH_TO_TALK_THRESHOLD 1500 // SBUS value above which the push-to-talk is considered active

// SBUS Push-to-talk
uint16_t sbusChannels[24];
SBUSHandler sbusHandler(true);
bool pushToTalkActive = false;
bool lastPushToTalkActive = false;

// ============================================================
// AUDIO OBJECTS
// ============================================================

AudioInputI2S          micInput;

// Actual upward pitch shifting
AudioEffectGranular    pitchShift;

// Broad cleanup EQ
AudioFilterBiquad      highPassFilter;
AudioFilterBiquad      lowPassFilter;

// Very subtle metallic movement
AudioEffectFlange      subtleFlange;

// Mix shifted voice and flange
AudioMixer4            outputMixer;

// Final level control
AudioAmplifier         finalAmplifier;

// Audio Shield output
AudioOutputI2S         audioOutput;

// Diagnostic level meters
AudioAnalyzePeak       inputPeak;
AudioAnalyzePeak       outputPeak;

// Audio Shield codec control
AudioControlSGTL5000   sgtl5000;


// ============================================================
// AUDIO CONNECTIONS
// ============================================================

// Microphone -> granular pitch shifter
AudioConnection patchCord1(
  micInput, 0,
  pitchShift, 0
);

// Pitch shifter -> high-pass filter
AudioConnection patchCord2(
  pitchShift, 0,
  highPassFilter, 0
);

// High-pass -> low-pass
AudioConnection patchCord3(
  highPassFilter, 0,
  lowPassFilter, 0
);

// Shifted and EQ'd voice -> mixer channel 0
AudioConnection patchCord4(
  lowPassFilter, 0,
  outputMixer, 0
);

// Shifted and EQ'd voice -> subtle flange
AudioConnection patchCord5(
  lowPassFilter, 0,
  subtleFlange, 0
);

// Flange -> mixer channel 1
AudioConnection patchCord6(
  subtleFlange, 0,
  outputMixer, 1
);

// Mixer -> final amplifier
AudioConnection patchCord7(
  outputMixer, 0,
  finalAmplifier, 0
);

// Final signal -> left output
AudioConnection patchCord8(
  finalAmplifier, 0,
  audioOutput, 0
);

// Final signal -> right output
AudioConnection patchCord9(
  finalAmplifier, 0,
  audioOutput, 1
);

// Input diagnostic meter
AudioConnection patchCord10(
  micInput, 0,
  inputPeak, 0
);

// Output diagnostic meter
AudioConnection patchCord11(
  finalAmplifier, 0,
  outputPeak, 0
);


// ============================================================
// GRANULAR PITCH-SHIFT MEMORY
// ============================================================

// The official Teensy example uses a substantial dedicated
// granular buffer. This size is approximately 290 ms at 44.1 kHz.
#define GRANULAR_MEMORY_SIZE 12800

int16_t granularMemory[GRANULAR_MEMORY_SIZE];


// ============================================================
// FLANGE MEMORY
// ============================================================

#define FLANGE_DELAY_LENGTH (6 * AUDIO_BLOCK_SAMPLES)

int16_t flangeDelayLine[FLANGE_DELAY_LENGTH];


// ============================================================
// ADJUSTABLE SETTINGS
// ============================================================

// ------------------------------------------------------------
// INPUT / OUTPUT
// ------------------------------------------------------------

const int AUDIO_INPUT_SOURCE = AUDIO_INPUT_LINEIN; // AUDIO_INPUT_MIC or AUDIO_INPUT_LINEIN
const float HEADPHONE_VOLUME = 0.65f;
// AUDIO_INPUT_LINEIN with a 3.5mm Breakout board, this works GREAT with a DJI MIC 2 Line Out->Audio Shield LINEIN
//    Tip to Audio Shield L
//    Ring to Audio Shield R
//    Sleeve to Audio Shield GND

// ------------------------------------------------------------
// PITCH
// ------------------------------------------------------------

// Granular grain length in milliseconds.
//
// Larger grain:
//   Smoother voice, slightly more latency
//
// Smaller grain:
//   More synthetic/artifact-heavy voice

// Pitch playback-speed ratio:
//
// 1.000 = original pitch
// 0.944 = approximately -1 semitone
// 0.891 = approximately -2 semitones
// 0.841 = approximately -3 semitones
// 1.059 = approximately +1 semitone
// 1.122 = approximately +2 semitones
// 1.189 = approximately +3 semitones
// 1.260 = approximately +4 semitones
//
// B3NT uses approximately +5 semitones.

#if DROID_B3NT == 1
// higher pitch, more metallic
const int PITCH_GRAIN_MS = 50;
const float PITCH_RATIO = 1.322f;
// Keep the bandwidth open enough to avoid PA/metro coloration.
const float HIGH_PASS_HZ = 130.0f;
const float LOW_PASS_HZ  = 7500.0f;
// Keep the flange shallow. Pitch shift is now responsible
// for the primary character change.
const int FLANGE_OFFSET = FLANGE_DELAY_LENGTH / 8;
const int FLANGE_DEPTH  = FLANGE_DELAY_LENGTH / 40;
const double FLANGE_RATE_HZ = 0.12;
const float PITCHED_LEVEL = 0.92f;
const float FLANGE_LEVEL  = 0.08f;
#elif DROID_B2EMO == 1
const int PITCH_GRAIN_MS = 25; // Shorter grains make the shifted voice more textured and synthetic.
const float PITCH_RATIO = 0.9464f; // Below 1.0 lowers pitch; 0.944 is about one semitone below natural.
const float HIGH_PASS_HZ = 200.0f; // Removes low rumble and some vocal body for a PA-like sound.
const float LOW_PASS_HZ  = 4000.0f; // Rolls off crisp highs, narrowing the voice toward a speaker-like tone.
const int FLANGE_OFFSET = FLANGE_DELAY_LENGTH / 8; // Base delay shifts the flange's metallic comb-filter tone.
const int FLANGE_DEPTH  = FLANGE_DELAY_LENGTH / 24; // Greater depth makes the metallic pitch/filter sweep more pronounced.
const double FLANGE_RATE_HZ = 0.22; // Sweep speed in cycles per second; higher values sound faster.
const float PITCHED_LEVEL = 0.88f; // Level of the main pitch-shifted voice in the output mix.
const float FLANGE_LEVEL  = 0.14f; // Level of the flanged copy; raise for more metallic modulation.
#endif


// ------------------------------------------------------------
// EFFECT MIX
// ------------------------------------------------------------

// Channel 0 is the pitched, EQ'd voice.
// Channel 1 is the pitched voice after subtle flange.
//
// There is no direct, original-pitch path in this sketch.

// Final digital gain
const float FINAL_GAIN = 0.90f;


// ============================================================
// DIAGNOSTIC TIMER
// ============================================================

unsigned long lastMeterPrint = 0;


// ============================================================
// SETUP
// ============================================================

void setup()
{
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);

  Serial.begin(115200);
  delay(500);
  
#if DROID_B2EMO_TOOL_SPINNER == 1
  toolspin_begin();
#endif

  // Initialize SBUS and motor controller
  sbusHandler.begin();
  printf("SBUS-24 handler initialized PIN: %d\n", SBUS_PIN);
  printf("Push-to-talk channel: %d, threshold: %d\n", PUSH_TO_TALK_CHANNEL + 1, PUSH_TO_TALK_THRESHOLD);
  
  // Granular pitch shifting and flange both need extra blocks.
  AudioMemory(120);

  // ----------------------------------------------------------
  // AUDIO SHIELD
  // ----------------------------------------------------------

  bool codecDetected = sgtl5000.enable();

  Serial.print("Codec detected: ");
  Serial.println(codecDetected ? "YES" : "NO");

  sgtl5000.inputSelect(AUDIO_INPUT_SOURCE);

  sgtl5000.volume(HEADPHONE_VOLUME);
  sgtl5000.unmuteHeadphone();

  // ----------------------------------------------------------
  // GRANULAR PITCH SHIFT
  // ----------------------------------------------------------

  // Assign dedicated memory to the granular effect.
  pitchShift.begin(
    granularMemory,
    GRANULAR_MEMORY_SIZE
  );

  // Begin pitch-shift mode with a 50 ms grain.
  pitchShift.beginPitchShift(PITCH_GRAIN_MS);

  // Values above 1.0 raise the pitch.
  pitchShift.setSpeed(PITCH_RATIO);

  // ----------------------------------------------------------
  // BROAD EQ
  // ----------------------------------------------------------

  highPassFilter.setHighpass(
    0,
    HIGH_PASS_HZ,
    0.707f
  );

  lowPassFilter.setLowpass(
    0,
    LOW_PASS_HZ,
    0.707f
  );

  // ----------------------------------------------------------
  // SUBTLE FLANGE
  // ----------------------------------------------------------

  subtleFlange.begin(
    flangeDelayLine,
    FLANGE_DELAY_LENGTH,
    FLANGE_OFFSET,
    FLANGE_DEPTH,
    FLANGE_RATE_HZ
  );

  // ----------------------------------------------------------
  // OUTPUT MIX
  // ----------------------------------------------------------

  outputMixer.gain(0, PITCHED_LEVEL);
  outputMixer.gain(1, FLANGE_LEVEL);
  outputMixer.gain(2, 0.0f);
  outputMixer.gain(3, 0.0f);

  finalAmplifier.gain(0.0f);

  digitalWrite(LED_BUILTIN, LOW);

  Serial.println();
  Serial.println("RX-24 Pitch Vocalizer Running");
  Serial.println("-----------------------------");

  Serial.print("Audio input: ");
  Serial.println(
    AUDIO_INPUT_SOURCE == AUDIO_INPUT_LINEIN ? "LINE IN" : "MIC"
  );

  Serial.print("Pitch ratio: ");
  Serial.println(PITCH_RATIO, 3);

  Serial.print("Grain length: ");
  Serial.print(PITCH_GRAIN_MS);
  Serial.println(" ms");

  Serial.print("High-pass: ");
  Serial.print(HIGH_PASS_HZ);
  Serial.println(" Hz");

  Serial.print("Low-pass: ");
  Serial.print(LOW_PASS_HZ);
  Serial.println(" Hz");

  Serial.print("Pitched/flange mix: ");
  Serial.print(PITCHED_LEVEL);
  Serial.print(" / ");
  Serial.println(FLANGE_LEVEL);
}


// ============================================================
// LOOP
// ============================================================

void loop()
{
  // Read SBUS channels
  bool channelsRead = sbusHandler.readChannels(sbusChannels);
  pushToTalkActive =
    channelsRead &&
    sbusChannels[PUSH_TO_TALK_CHANNEL] > PUSH_TO_TALK_THRESHOLD;

  if (pushToTalkActive != lastPushToTalkActive)
  {
    finalAmplifier.gain(pushToTalkActive ? FINAL_GAIN : 0.0f);
    lastPushToTalkActive = pushToTalkActive;
  }

  if (millis() - lastMeterPrint >= 250)
  {
    lastMeterPrint = millis();

    float inputLevel = -1.0f;
    float outputLevel = -1.0f;

    if (inputPeak.available())
    {
      inputLevel = inputPeak.read();
    }

    if (outputPeak.available())
    {
      outputLevel = outputPeak.read();
    }

    Serial.print("Input: ");
    Serial.print(inputLevel, 4);

    Serial.print("   Output: ");
    Serial.print(outputLevel, 4);

    Serial.print("   SBUS CH");
    Serial.print(PUSH_TO_TALK_CHANNEL + 1);
    Serial.print(": ");
    Serial.print(sbusChannels[PUSH_TO_TALK_CHANNEL]);

    Serial.print("   PTT: ");
    Serial.print(pushToTalkActive ? "true" : "false");

    Serial.print("   CPU: ");
    Serial.print(AudioProcessorUsage(), 1);
    Serial.print("%");

    Serial.print("   CPU max: ");
    Serial.print(AudioProcessorUsageMax(), 1);
    Serial.print("%");

    Serial.print("   Memory: ");
    Serial.print(AudioMemoryUsage());

    Serial.print("   Memory max: ");
    Serial.println(AudioMemoryUsageMax());
  }
}