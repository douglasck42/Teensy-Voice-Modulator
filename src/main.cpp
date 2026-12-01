/*
  Teensy 4.1 + Audio Shield Rev D
  RX-24 / DJ Rex-Inspired Vocalizer V4

  INPUT:
    Wireless receiver -> MIC input

  OUTPUT:
    Audio Shield headphone jack -> powered speakers

  PROCESSING:
    MIC
      -> Upward granular pitch shift
      -> Broad EQ
      -> Mostly pitched voice
      -> Very subtle flange
      -> Output

  This version deliberately removes:
    - Bitcrusher
    - Strong resonant band-pass filtering
    - Heavy flange
    - Dominant unprocessed voice

  The goal is a higher, animated droid voice rather than
  a metro announcement or heavily metallic robot.
*/

#include <Arduino.h>
#include <Audio.h>
#include <Wire.h>
#include <SPI.h>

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

// Your established working input gain
const int MIC_GAIN = 25;

// Audio Shield headphone output
const float HEADPHONE_VOLUME = 0.65f;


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
const int PITCH_GRAIN_MS = 50;

// Pitch playback-speed ratio:
//
// 1.000 = original pitch
// 1.059 = approximately +1 semitone
// 1.122 = approximately +2 semitones
// 1.189 = approximately +3 semitones
// 1.260 = approximately +4 semitones
//
// Start at +3 semitones for the higher RX-style voice.
const float PITCH_RATIO = 1.322f;


// ------------------------------------------------------------
// EQ
// ------------------------------------------------------------

// Keep the bandwidth open enough to avoid PA/metro coloration.
const float HIGH_PASS_HZ = 130.0f;
const float LOW_PASS_HZ  = 7500.0f;


// ------------------------------------------------------------
// SUBTLE FLANGE
// ------------------------------------------------------------

// Keep the flange shallow. Pitch shift is now responsible
// for the primary character change.
const int FLANGE_OFFSET = FLANGE_DELAY_LENGTH / 8;
const int FLANGE_DEPTH  = FLANGE_DELAY_LENGTH / 40;
const double FLANGE_RATE_HZ = 0.12;


// ------------------------------------------------------------
// EFFECT MIX
// ------------------------------------------------------------

// Channel 0 is the pitched, EQ'd voice.
// Channel 1 is the pitched voice after subtle flange.
//
// There is no direct, original-pitch path in this sketch.
const float PITCHED_LEVEL = 0.92f;
const float FLANGE_LEVEL  = 0.08f;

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

  // Granular pitch shifting and flange both need extra blocks.
  AudioMemory(120);

  // ----------------------------------------------------------
  // AUDIO SHIELD
  // ----------------------------------------------------------

  bool codecDetected = sgtl5000.enable();

  Serial.print("Codec detected: ");
  Serial.println(codecDetected ? "YES" : "NO");

  sgtl5000.inputSelect(AUDIO_INPUT_MIC);
  sgtl5000.micGain(MIC_GAIN);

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

  finalAmplifier.gain(FINAL_GAIN);

  digitalWrite(LED_BUILTIN, LOW);

  Serial.println();
  Serial.println("RX-24 Pitch Vocalizer Running");
  Serial.println("-----------------------------");

  Serial.print("Mic gain: ");
  Serial.println(MIC_GAIN);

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