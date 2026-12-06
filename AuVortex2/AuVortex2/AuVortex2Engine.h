// SPDX-License-Identifier: GPL-2.0-only

#ifndef AUVORTEX2_ENGINE_H
#define AUVORTEX2_ENGINE_H

#include <IOKit/audio/IOAudioEngine.h>

class IOAudioControl;
class IOAudioStream;
class IOBufferMemoryDescriptor;
class AuVortex2Hardware;
class AuVortex2Device;

class AuVortex2Engine : public IOAudioEngine
{
	OSDeclareDefaultStructors(AuVortex2Engine)
friend class AuVortex2Device;

private:
	SInt32 outputVolume;
	bool outputMuted;
SInt32 digitalVolume;
bool digitalMuted;
bool digitalOutput;
bool outputRunning;
	IOBufferMemoryDescriptor *outputDmaMemory;
	UInt8 *outputSampleBuffer;
	IOPhysicalAddress outputDmaAddress;
	bool outputDmaPrepared;
SInt32 inputVolume;
bool inputMuted;
bool threeDEnabled;
AuVortex2Device *device;
IOAudioStream *inputStream;
	AuVortex2Hardware *hardware;
	IOReturn setOutputVolume(SInt32 value);
	IOReturn setOutputMute(bool muted);
IOReturn setInputVolume(SInt32 value);
IOReturn setInputMute(bool muted);
IOReturn setThreeDEnabled(bool enabled);
	static IOReturn volumeControlChanged(
		OSObject *target, IOAudioControl *control,
		SInt32 oldValue, SInt32 newValue);
static IOReturn threeDControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue);
	static IOReturn muteControlChanged(
		OSObject *target, IOAudioControl *control,
		SInt32 oldValue, SInt32 newValue);
static IOReturn inputVolumeControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue);
static IOReturn inputMuteControlChanged(
OSObject *target, IOAudioControl *control,
SInt32 oldValue, SInt32 newValue);
bool createInputStream();
bool createInputControls();
bool createOutputBuffer();

public:
bool initForDevice(AuVortex2Device *owner, AuVortex2Hardware *sharedHardware,
                   bool isDigitalOutput);
	virtual bool init(OSDictionary *properties = 0);
	virtual bool initHardware(IOService *provider);
	virtual void free();
	virtual UInt32 getCurrentSampleFrame();
	virtual IOReturn performAudioEngineStart();
	virtual IOReturn performAudioEngineStop();
	virtual IOReturn clipOutputSamples(
		const void *mixBuffer, void *sampleBuffer,
		UInt32 firstSampleFrame, UInt32 numSampleFrames,
		const IOAudioStreamFormat *streamFormat,
		IOAudioStream *audioStream);
virtual IOReturn convertInputSamples(
const void *sampleBuffer, void *destinationBuffer,
UInt32 firstSampleFrame, UInt32 numSampleFrames,
const IOAudioStreamFormat *streamFormat,
IOAudioStream *audioStream);
};

#endif
