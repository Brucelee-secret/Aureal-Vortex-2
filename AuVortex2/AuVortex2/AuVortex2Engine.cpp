// SPDX-License-Identifier: GPL-2.0-only

#include "AuVortex2Engine.h"
#include "AuVortex2Device.h"
#include "AuVortex2Hardware.h"

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/audio/IOAudioLevelControl.h>
#include <IOKit/audio/IOAudioStream.h>
#include <IOKit/audio/IOAudioToggleControl.h>
#include <IOKit/audio/IOAudioDefines.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>

OSDefineMetaClassAndStructors(AuVortex2Engine, IOAudioEngine)

static const UInt32 kAuVortex2VolumeControlID = 1;
static const UInt32 kAuVortex2MuteControlID = 2;
static const UInt32 kAuVortex2InputVolumeControlID = 3;
static const UInt32 kAuVortex2InputMuteControlID = 4;
static const UInt32 kAuVortex2ThreeDControlID = 0x41553344U; // "AU3D"
static const UInt32 kAuVortex2OutputStreamID = 1;
static const UInt32 kAuVortex2InputStreamID = 2;
static const UInt32 kAuVortex2RingSampleFrames = 2048;
static const UInt32 kAuVortex2RingBytes = 8192;
static const UInt32 kAuVortex2PeriodBytes = 2048;
static const UInt32 kAuVortex2PeriodCount = 4;
static const UInt64 kAuVortex2DmaAddressMask = 0xffffffffULL;
static const UInt32 kAuVortex2OutputChannels = 2;
static const UInt32 kAuVortex2InputChannels = 2;

// IOAudioFamily's mix buffer contains interleaved IEEE-754 float samples.
// Convert the float bit pattern with integer arithmetic so this kernel path
// does not execute floating-point instructions.
static SInt16 auVortex2FloatBitsToSInt16(UInt32 bits)
{
	const bool negative = (bits & 0x80000000U) != 0;
	const UInt32 exponent = (bits >> 23) & 0xffU;
	const UInt32 fraction = bits & 0x007fffffU;

	if (exponent == 0xffU) {
		if (fraction != 0) {
			return 0;
		}
		return negative ? (SInt16)-32768 : (SInt16)32767;
	}

	// Zero and denormalized values are below the S16 quantization step.
	if (exponent == 0) {
		return 0;
	}

	// Normalized values at or beyond full scale saturate.
	if (exponent > 127U || (exponent == 127U && fraction != 0)) {
		return negative ? (SInt16)-32768 : (SInt16)32767;
	}

	const UInt32 significand = 0x00800000U | fraction;
	const UInt32 scale = negative ? 32768U : 32767U;
	const UInt64 product = (UInt64)significand * (UInt64)scale;
	const UInt32 shift = 150U - exponent;
	if (shift >= 64U) {
		return 0;
	}

	const UInt64 rounded = product + (((UInt64)1) << (shift - 1U));
	UInt64 magnitude = rounded >> shift;
	if (magnitude > scale) {
		magnitude = scale;
	}

	const SInt32 signedValue = negative
		? -(SInt32)magnitude : (SInt32)magnitude;
	return (SInt16)signedValue;
}

static UInt32 auVortex2SInt16ToFloatBits(SInt16 sample)
{
	const bool negative = sample < 0;
	const UInt32 magnitude = negative
		? (UInt32)(-(SInt32)sample) : (UInt32)sample;
	UInt32 highestBit = 0;
	UInt32 significand;
	UInt32 exponent;

	if (magnitude == 0) {
		return 0;
	}
	while ((magnitude >> (highestBit + 1)) != 0) {
		++highestBit;
	}
	significand = magnitude << (23 - highestBit);
	exponent = 112 + highestBit;
	return (negative ? 0x80000000U : 0) |
	       (exponent << 23) |
	       (significand & 0x007fffffU);
}

class AuVortex2Stream : public IOAudioStream
{
	OSDeclareDefaultStructors(AuVortex2Stream)

public:
	bool initForEngine(IOAudioEngine *engine, IOAudioStreamDirection direction,
	                   UInt32 startingChannelID, const char *description)
	{
		return initWithAudioEngine(engine, direction, startingChannelID,
		                           description);
	}
};

OSDefineMetaClassAndStructors(AuVortex2Stream, IOAudioStream)

bool AuVortex2Engine::init(OSDictionary *properties)
{
	outputVolume = 100;
	outputMuted = false;
	digitalVolume = 100;
	digitalMuted = false;
	digitalOutput = false;
	outputRunning = false;
	outputDmaMemory = 0;
	outputSampleBuffer = 0;
	outputDmaAddress = 0;
	outputDmaPrepared = false;
	inputVolume = 50;
	inputMuted = false;
	threeDEnabled = false;
	device = 0;
	inputStream = 0;
	hardware = 0;
	return IOAudioEngine::init(properties);
}

bool AuVortex2Engine::initForDevice(
	AuVortex2Device *owner, AuVortex2Hardware *sharedHardware,
	bool isDigitalOutput)
{
	if (owner == 0 || sharedHardware == 0 ||
	    !sharedHardware->isReady()) {
		return false;
	}
	outputVolume = 100;
	outputMuted = false;
	digitalVolume = 100;
	digitalMuted = false;
	digitalOutput = isDigitalOutput;
	outputRunning = false;
	outputDmaMemory = 0;
	outputSampleBuffer = 0;
	outputDmaAddress = 0;
	outputDmaPrepared = false;
	inputVolume = sharedHardware->getInputVolume();
	inputMuted = sharedHardware->isInputMuted();
	threeDEnabled = sharedHardware->isThreeDEnabled();
	device = owner;
	inputStream = 0;
	hardware = sharedHardware;
	return IOAudioEngine::init(0);
}

bool AuVortex2Engine::initHardware(IOService *provider)
{
	if (!IOAudioEngine::initHardware(provider)) {
		return false;
	}
	if (hardware == 0 || !hardware->isReady() ||
	    (digitalOutput && !hardware->isSPDIFAvailable())) {
		return false;
	}
	if (!createOutputBuffer()) {
		IOLog("AuVortex2: output DMA ring allocation failed\n");
		return false;
	}

	setName(digitalOutput ? "Aureal Vortex 2 S/PDIF Output" :
	                       "Aureal Vortex 2 Analog Output");
	setDescription(digitalOutput ?
		"Aureal Vortex 2 Digital Output (S/PDIF)" :
		"Aureal Vortex 2 Analog Output");
	// The DMA ring is 4 x 512-frame periods, so IOAudioFamily must see
	// the full 2048-frame ring rather than a single DMA period.
	setNumSampleFramesPerBuffer(kAuVortex2RingSampleFrames);
	setSampleLatency(0);

	IOAudioSampleRate sampleRate;
	sampleRate.whole = digitalOutput ? 48000 : 44100;
	sampleRate.fraction = 0;
	setSampleRate(&sampleRate);

	AuVortex2Stream *stream = new AuVortex2Stream;
	if (stream == 0 ||
	    !stream->initForEngine(this, kIOAudioStreamDirectionOutput,
	                           kAuVortex2OutputStreamID,
	                           digitalOutput ? "S/PDIF PCM" :
	                                           "Stereo Output")) {
		if (stream != 0) {
			stream->release();
		}
		return false;
	}

	IOAudioStreamFormat format;
	bzero(&format, sizeof(format));
	format.fNumChannels = 2;
	format.fSampleFormat = kIOAudioStreamSampleFormatLinearPCM;
	format.fNumericRepresentation =
		kIOAudioStreamNumericRepresentationSignedInt;
	format.fBitDepth = 16;
	format.fBitWidth = 16;
	format.fAlignment = kIOAudioStreamAlignmentLowByte;
	format.fByteOrder = kIOAudioStreamByteOrderLittleEndian;
	format.fIsMixable = true;

	IOAudioSampleRate minimumRate;
	IOAudioSampleRate maximumRate;
	minimumRate.whole = sampleRate.whole;
	minimumRate.fraction = 0;
	maximumRate = minimumRate;

	stream->addAvailableFormat(&format, &minimumRate, &maximumRate);
	if (!hardware->attachOutputStream(
		    stream, outputSampleBuffer, outputDmaAddress) ||
	    stream->setFormat(&format) != kIOReturnSuccess ||
	    addAudioStream(stream) != kIOReturnSuccess) {
		stream->release();
		return false;
	}
	stream->release();

	if (!digitalOutput && hardware->isInputAvailable()) {
		if (createInputStream()) {
			inputVolume = hardware->getInputVolume();
			inputMuted = hardware->isInputMuted();
			if (!createInputControls()) {
				IOLog("AuVortex2: microphone controls were not registered\n");
			}
		} else {
			IOLog("AuVortex2: microphone stream unavailable; output remains enabled\n");
		}
	}

	IOAudioLevelControl *volume = IOAudioLevelControl::createVolumeControl(
		digitalOutput ? digitalVolume : outputVolume,
		0,
		100,
		(IOFixed)((digitalOutput ? -46 : -60) * 65536),
		(IOFixed)0,
		kIOAudioControlChannelIDAll,
		digitalOutput ? "S/PDIF Volume" : "Output Volume",
		kAuVortex2VolumeControlID,
		kIOAudioControlUsageOutput);
	if (volume == 0) {
		return false;
	}

	volume->setName(digitalOutput ? "S/PDIF Volume" : "Output Volume");
	volume->setValueChangeHandler(volumeControlChanged, this);
	IOReturn controlResult = addDefaultAudioControl(volume);
	volume->release();
if (controlResult != kIOReturnSuccess) {
return false;
}

IOAudioToggleControl *mute = IOAudioToggleControl::createMuteControl(
digitalOutput ? digitalMuted : outputMuted,
kIOAudioControlChannelIDAll,
0,
kAuVortex2MuteControlID,
kIOAudioControlUsageOutput);
if (mute == 0) {
return false;
}
mute->setName(digitalOutput ? "S/PDIF Mute" : "Mute");
mute->setValueChangeHandler(muteControlChanged, this);
controlResult = addDefaultAudioControl(mute);
mute->release();
if (controlResult != kIOReturnSuccess) {
return false;
}

if (!digitalOutput && hardware->isThreeDControlAvailable()) {
IOAudioToggleControl *threeD = IOAudioToggleControl::create(
threeDEnabled,
kIOAudioControlChannelIDAll,
kIOAudioControlChannelNameAll,
kAuVortex2ThreeDControlID,
0,
kIOAudioControlUsageOutput);
if (threeD != 0) {
threeD->setName("3D Wide");
threeD->setValueChangeHandler(threeDControlChanged, this);
controlResult = addDefaultAudioControl(threeD);
threeD->release();
if (controlResult != kIOReturnSuccess) {
IOLog("AuVortex2: could not register 3D Wide control: 0x%08x\n",
      (unsigned)controlResult);
}
} else {
IOLog("AuVortex2: could not allocate 3D Wide control\n");
}
}
return true;
}

bool AuVortex2Engine::createOutputBuffer()
{
	outputDmaMemory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
		kernel_task,
		(IODirection)(kIODirectionInOut | kIOMemoryPhysicallyContiguous),
		kAuVortex2RingBytes,
		kAuVortex2DmaAddressMask);
	if (outputDmaMemory == 0 ||
	    outputDmaMemory->prepare() != kIOReturnSuccess) {
		if (outputDmaMemory != 0) {
			outputDmaMemory->release();
			outputDmaMemory = 0;
		}
		return false;
	}
	outputDmaPrepared = true;
	outputSampleBuffer = (UInt8 *)outputDmaMemory->getBytesNoCopy();
	if (outputSampleBuffer == 0) {
		return false;
	}
	bzero(outputSampleBuffer, kAuVortex2RingBytes);

	IOByteCount contiguousLength = 0;
	IOPhysicalAddress baseAddress =
		outputDmaMemory->getPhysicalSegment(0, &contiguousLength);
	if (baseAddress == 0 || contiguousLength < kAuVortex2RingBytes ||
	    ((UInt64)baseAddress & 0x0fff) != 0 ||
	    (UInt64)baseAddress + kAuVortex2RingBytes - 1 >
	        kAuVortex2DmaAddressMask) {
		outputSampleBuffer = 0;
		return false;
	}
	for (UInt32 page = 0; page < kAuVortex2PeriodCount; ++page) {
		IOByteCount pageLength = 0;
		IOPhysicalAddress pageAddress =
			outputDmaMemory->getPhysicalSegment(
				page * kAuVortex2PeriodBytes, &pageLength);
		if ((UInt64)pageAddress !=
		        (UInt64)baseAddress + page * kAuVortex2PeriodBytes ||
		    pageLength < kAuVortex2PeriodBytes) {
			outputSampleBuffer = 0;
			return false;
		}
	}
	outputDmaAddress = baseAddress;
	return true;
}

bool AuVortex2Engine::createInputStream()
{
	IOAudioSampleRate sampleRate;
	IOAudioStreamFormat format;
	AuVortex2Stream *stream = new AuVortex2Stream;
	if (stream == 0) {
		return false;
	}
	if (!stream->initForEngine(this, kIOAudioStreamDirectionInput,
	                           kAuVortex2InputStreamID,
	                           "Microphone Input") ||
	    !hardware->attachInputStream(stream)) {
		stream->release();
		return false;
	}

	bzero(&format, sizeof(format));
	format.fNumChannels = kAuVortex2InputChannels;
	format.fSampleFormat = kIOAudioStreamSampleFormatLinearPCM;
	format.fNumericRepresentation =
		kIOAudioStreamNumericRepresentationSignedInt;
	format.fBitDepth = 16;
	format.fBitWidth = 16;
	format.fAlignment = kIOAudioStreamAlignmentLowByte;
	format.fByteOrder = kIOAudioStreamByteOrderLittleEndian;
	format.fIsMixable = true;

	sampleRate.whole = 44100;
	sampleRate.fraction = 0;
	stream->addAvailableFormat(&format, &sampleRate, &sampleRate);
	if (stream->setFormat(&format) != kIOReturnSuccess ||
	    addAudioStream(stream) != kIOReturnSuccess) {
		stream->release();
		return false;
	}
	inputStream = stream;
	stream->release();
	return true;
}

bool AuVortex2Engine::createInputControls()
{
	IOAudioLevelControl *volume = IOAudioLevelControl::createVolumeControl(
		inputVolume,
		0,
		100,
		(IOFixed)(-22 * 65536),
		(IOFixed)(22 * 65536),
		kIOAudioControlChannelIDAll,
		"Microphone Volume",
		kAuVortex2InputVolumeControlID,
		kIOAudioControlUsageInput);
	if (volume == 0) {
		return false;
	}
	volume->setName("Microphone Volume");
	volume->setValueChangeHandler(inputVolumeControlChanged, this);
	IOReturn result = addDefaultAudioControl(volume);
	volume->release();
	if (result != kIOReturnSuccess) {
		return false;
	}

	IOAudioToggleControl *mute = IOAudioToggleControl::createMuteControl(
		inputMuted,
		kIOAudioControlChannelIDAll,
		0,
		kAuVortex2InputMuteControlID,
		kIOAudioControlUsageInput);
	if (mute == 0) {
		return false;
	}
	mute->setName("Microphone Mute");
	mute->setValueChangeHandler(inputMuteControlChanged, this);
	result = addDefaultAudioControl(mute);
	mute->release();
	return result == kIOReturnSuccess;
}

IOReturn AuVortex2Engine::volumeControlChanged(
	OSObject *target, IOAudioControl *control,
	SInt32 oldValue, SInt32 newValue)
{
	AuVortex2Engine *engine = OSDynamicCast(AuVortex2Engine, target);
	if (engine == 0 || control == 0 ||
	    control->getControlID() != kAuVortex2VolumeControlID) {
		return kIOReturnBadArgument;
	}
	if (oldValue == newValue) {
		return kIOReturnSuccess;
	}
	return engine->setOutputVolume(newValue);
}

IOReturn AuVortex2Engine::setOutputVolume(SInt32 value)
{
	if (value < 0) {
		value = 0;
	} else if (value > 100) {
		value = 100;
	}
	if (digitalOutput) {
		digitalVolume = value;
	} else {
		outputVolume = value;
	}
	if (!digitalOutput && hardware != 0 && hardware->isReady()) {
		hardware->setOutputVolume(value);
	}
	return kIOReturnSuccess;
}

IOReturn AuVortex2Engine::muteControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue)
{
AuVortex2Engine *engine = OSDynamicCast(AuVortex2Engine, target);
if (engine == 0 || control == 0 ||
    control->getControlID() != kAuVortex2MuteControlID) {
return kIOReturnBadArgument;
}
if (oldValue == newValue) {
return kIOReturnSuccess;
}
return engine->setOutputMute(newValue != 0);
}

IOReturn AuVortex2Engine::setOutputMute(bool muted)
{
	if (digitalOutput) {
		digitalMuted = muted;
	} else {
		outputMuted = muted;
	}
	if (!digitalOutput && hardware != 0 && hardware->isReady()) {
hardware->setOutputMute(muted);
}
return kIOReturnSuccess;
}

IOReturn AuVortex2Engine::inputVolumeControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue)
{
	AuVortex2Engine *engine = OSDynamicCast(AuVortex2Engine, target);
	if (engine == 0 || control == 0 ||
	    control->getControlID() != kAuVortex2InputVolumeControlID) {
		return kIOReturnBadArgument;
	}
	if (oldValue == newValue) {
		return kIOReturnSuccess;
	}
	return engine->setInputVolume(newValue);
}

IOReturn AuVortex2Engine::setInputVolume(SInt32 value)
{
	if (value < 0) {
		value = 0;
	} else if (value > 100) {
		value = 100;
	}
	if (hardware == 0 || !hardware->setInputVolume(value)) {
		return kIOReturnIOError;
	}
	inputVolume = value;
	return kIOReturnSuccess;
}

IOReturn AuVortex2Engine::inputMuteControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue)
{
	AuVortex2Engine *engine = OSDynamicCast(AuVortex2Engine, target);
	if (engine == 0 || control == 0 ||
	    control->getControlID() != kAuVortex2InputMuteControlID ||
	    (newValue != 0 && newValue != 1)) {
		return kIOReturnBadArgument;
	}
	if (oldValue == newValue) {
		return kIOReturnSuccess;
	}
	return engine->setInputMute(newValue != 0);
}

IOReturn AuVortex2Engine::setInputMute(bool muted)
{
	if (hardware == 0 || !hardware->setInputMute(muted)) {
		return kIOReturnIOError;
	}
	inputMuted = muted;
	return kIOReturnSuccess;
}

IOReturn AuVortex2Engine::threeDControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue)
{
AuVortex2Engine *engine = OSDynamicCast(AuVortex2Engine, target);
if (engine == 0 || control == 0 ||
    control->getControlID() != kAuVortex2ThreeDControlID ||
    (newValue != 0 && newValue != 1)) {
return kIOReturnBadArgument;
}
if (oldValue == newValue) {
return kIOReturnSuccess;
}
return engine->setThreeDEnabled(newValue != 0);
}

IOReturn AuVortex2Engine::setThreeDEnabled(bool enabled)
{
if (hardware == 0 || !hardware->isThreeDControlAvailable()) {
return kIOReturnNotReady;
}
if (!hardware->setThreeDEnabled(enabled)) {
return kIOReturnIOError;
}
threeDEnabled = enabled;
return kIOReturnSuccess;
}

UInt32 AuVortex2Engine::getCurrentSampleFrame()
{
	bool wrapped = false;
	UInt32 frame = hardware != 0
		? hardware->currentSampleFrame(&wrapped) : 0;
	if (wrapped) {
		takeTimeStamp();
	}
	return frame;
}

IOReturn AuVortex2Engine::performAudioEngineStart()
{
	if (device == 0 || hardware == 0) {
		return kIOReturnError;
	}
	IOReturn result = device->startOutputEngine(this, digitalOutput);
	if (result != kIOReturnSuccess) {
		return result;
	}
	// Establish the initial hardware position/time pair for IOAudioFamily's
	// erase-head and client-buffer scheduling.
	takeTimeStamp(false);
	return kIOReturnSuccess;
}

IOReturn AuVortex2Engine::performAudioEngineStop()
{
	return device != 0
		? device->stopOutputEngine(this) : kIOReturnSuccess;
}

IOReturn AuVortex2Engine::clipOutputSamples(
	const void *mixBuffer, void *sampleBuffer,
	UInt32 firstSampleFrame, UInt32 numSampleFrames,
	const IOAudioStreamFormat *streamFormat,
	IOAudioStream *audioStream)
{
	(void)audioStream;
	if (mixBuffer == 0 || sampleBuffer == 0 || streamFormat == 0) {
		return kIOReturnBadArgument;
	}
	if (streamFormat->fNumChannels != kAuVortex2OutputChannels ||
	    streamFormat->fSampleFormat != kIOAudioStreamSampleFormatLinearPCM ||
	    streamFormat->fNumericRepresentation !=
	        kIOAudioStreamNumericRepresentationSignedInt ||
	    streamFormat->fBitDepth != 16 || streamFormat->fBitWidth != 16 ||
	    streamFormat->fByteOrder != kIOAudioStreamByteOrderLittleEndian ||
	    !streamFormat->fIsMixable) {
		return kIOReturnUnsupported;
	}

	const UInt32 ringFrames = getNumSampleFramesPerBuffer();
	if (firstSampleFrame > ringFrames ||
	    numSampleFrames > ringFrames - firstSampleFrame) {
		return kIOReturnBadArgument;
	}

	const UInt8 *source = (const UInt8 *)mixBuffer;
	UInt8 *destination = (UInt8 *)sampleBuffer;
	const UInt32 firstSample =
		firstSampleFrame * kAuVortex2OutputChannels;
	for (UInt32 frame = 0; frame < numSampleFrames; ++frame) {
		for (UInt32 channel = 0;
		     channel < kAuVortex2OutputChannels; ++channel) {
			const UInt32 sampleIndex =
				firstSample + frame * kAuVortex2OutputChannels + channel;
			UInt32 floatBits = 0;
			SInt16 outputSample = 0;
			bcopy(source + sampleIndex * sizeof(floatBits),
			      &floatBits, sizeof(floatBits));
			outputSample = auVortex2FloatBitsToSInt16(floatBits);
			if (digitalOutput) {
				if (digitalMuted) {
					outputSample = 0;
				} else {
					SInt32 scaled = (SInt32)outputSample *
					                digitalVolume;
					scaled += scaled >= 0 ? 50 : -50;
					outputSample = (SInt16)(scaled / 100);
				}
			}
			bcopy(&outputSample,
			      destination + sampleIndex * sizeof(outputSample),
			      sizeof(outputSample));
		}
	}
	return kIOReturnSuccess;
}

IOReturn AuVortex2Engine::convertInputSamples(
	const void *sampleBuffer, void *destinationBuffer,
	UInt32 firstSampleFrame, UInt32 numSampleFrames,
	const IOAudioStreamFormat *streamFormat,
	IOAudioStream *audioStream)
{
	if (sampleBuffer == 0 || destinationBuffer == 0 ||
	    streamFormat == 0 || audioStream != inputStream) {
		return kIOReturnBadArgument;
	}
	if (streamFormat->fNumChannels != kAuVortex2InputChannels ||
	    streamFormat->fSampleFormat != kIOAudioStreamSampleFormatLinearPCM ||
	    streamFormat->fNumericRepresentation !=
	        kIOAudioStreamNumericRepresentationSignedInt ||
	    streamFormat->fBitDepth != 16 || streamFormat->fBitWidth != 16 ||
	    streamFormat->fByteOrder != kIOAudioStreamByteOrderLittleEndian ||
	    !streamFormat->fIsMixable) {
		return kIOReturnUnsupported;
	}

	const UInt32 ringFrames = getNumSampleFramesPerBuffer();
	if (firstSampleFrame >= ringFrames || numSampleFrames > ringFrames) {
		return kIOReturnBadArgument;
	}

	const UInt8 *source = (const UInt8 *)sampleBuffer;
	UInt8 *destination = (UInt8 *)destinationBuffer;
	UInt32 sourceFrame = firstSampleFrame;
	for (UInt32 frame = 0; frame < numSampleFrames; ++frame) {
		for (UInt32 channel = 0;
		     channel < kAuVortex2InputChannels; ++channel) {
			SInt16 inputSample = 0;
			bcopy(source +
			      (sourceFrame * kAuVortex2InputChannels + channel) *
			          sizeof(inputSample),
			      &inputSample, sizeof(inputSample));
			const UInt32 floatBits =
				auVortex2SInt16ToFloatBits(inputSample);
			bcopy(&floatBits,
			      destination +
			      (frame * kAuVortex2InputChannels + channel) *
			          sizeof(floatBits),
			      sizeof(floatBits));
		}
		if (++sourceFrame == ringFrames) {
			sourceFrame = 0;
		}
	}
	return kIOReturnSuccess;
}

void AuVortex2Engine::free()
{
	if (device != 0 && outputRunning) {
		device->stopOutputEngine(this);
	}
	IOAudioEngine::free();
	inputStream = 0;
	if (outputDmaMemory != 0) {
		if (outputDmaPrepared) {
			outputDmaMemory->complete();
			outputDmaPrepared = false;
		}
		outputDmaMemory->release();
		outputDmaMemory = 0;
	}
	outputSampleBuffer = 0;
	outputDmaAddress = 0;
	hardware = 0;
	device = 0;
}
