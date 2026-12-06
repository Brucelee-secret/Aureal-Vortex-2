/*
 * SPDX-License-Identifier: GPL-2.0-only
 * Aureal Vortex 2 AU8830 analog audio support, adapted from the Linux ALSA
 * au88x0 driver. See COPYING and THIRD-PARTY-NOTICES.
 */

#ifndef AUVORTEX2_HARDWARE_H
#define AUVORTEX2_HARDWARE_H

#include <IOKit/IOTypes.h>

class IOService;
class IOAudioStream;
class IOPCIDevice;
class IOMemoryMap;
class IOBufferMemoryDescriptor;

enum AuVortex2PlaybackRoute {
	kAuVortex2PlaybackRouteNone = 0,
	kAuVortex2PlaybackRouteAnalog = 1,
	kAuVortex2PlaybackRouteSPDIF = 2
};

class AuVortex2Hardware
{
public:
	AuVortex2Hardware();
	~AuVortex2Hardware();

	bool initialize(IOService *provider);
	bool attachOutputStream(IOAudioStream *stream, UInt8 *sampleBuffer,
	                        IOPhysicalAddress dmaAddress);
bool attachInputStream(IOAudioStream *stream);
	void shutdown();
	bool startPlayback(IOPhysicalAddress dmaAddress);
	void stopPlayback();
bool startCapture();
void stopCapture();
	UInt32 currentSampleFrame(bool *wrapped);
	void setOutputVolume(SInt32 value);
void setOutputMute(bool muted);
	bool setPlaybackRoute(AuVortex2PlaybackRoute route);
bool setInputVolume(SInt32 value);
bool setInputMute(bool muted);
	bool isSPDIFAvailable() const { return spdifAvailable; }
bool setThreeDEnabled(bool enabled);
bool isThreeDControlAvailable() const { return threeDControlAvailable; }
bool isThreeDEnabled() const { return threeDEnabled; }
bool isInputAvailable() const { return captureAvailable; }
SInt32 getInputVolume() const { return inputVolume; }
bool isInputMuted() const { return inputMuted; }
	bool isReady() const { return ready; }

private:
	bool mapDevice(IOService *provider);
	bool initializeChip();
	bool initializeCodec();
bool initializeThreeD();
bool restoreThreeDState();
bool allocateCaptureBuffer();
bool initializeInputCodec();
bool initializeCaptureRoute();
	bool initializeSPDIF();
	void applyPlaybackRouteVolumes();
bool applyInputGain();
	bool initializeMixer();
	bool initializeSourceBlocks();
	bool initializeFifos();
	bool initializeAdbRoutes();
bool configureSource(UInt32 source, UInt32 sampleRate, bool playback);
	bool addAdbRoute(UInt32 channel, UInt32 source, UInt32 destination);
	bool addSourceChannel(UInt32 source, UInt32 channel);
	bool addMixerChannel(UInt32 mix, UInt32 channel);
	void enableMixerInput(UInt32 mix, UInt32 input);
	void setMixerInputVolume(UInt32 mix, UInt32 input, UInt8 volume);
	void setMixerOutputVolume(UInt32 mix, UInt8 volume);
	void setAdbFifo(UInt32 fifo, bool stereo, bool valid, bool empty);
	void clearAdbFifo(UInt32 fifo);
	void writeRegister(UInt32 offset, UInt32 value);
	UInt32 readRegister(UInt32 offset);
	bool codecWrite(UInt16 address, UInt16 value);
bool codecRead(UInt16 address, UInt16 *value);
	bool waitForCodec();
	void releaseResources();

	IOPCIDevice *pciDevice;
	IOMemoryMap *registerMap;
	volatile UInt8 *registers;
IOBufferMemoryDescriptor *captureDmaMemory;
UInt8 *captureSampleBuffer;
UInt32 captureDmaAddress;
bool captureDmaPrepared;
	bool ready;
	bool playbackRunning;
bool captureRunning;
	bool fifoValid;
bool captureAvailable;
bool inputCodecReady;
	SInt32 outputVolume;
bool outputMuted;
SInt32 inputVolume;
bool inputMuted;
bool threeDControlAvailable;
bool threeDEnabled;
	bool spdifAvailable;
bool threeDOriginalSaved;
UInt16 threeDOriginalControl;
UInt16 threeDOriginalGeneralPurpose;
	UInt32 lastFrame;
	AuVortex2PlaybackRoute playbackRoute;
};

#endif
