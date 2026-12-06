/*
 * SPDX-License-Identifier: GPL-2.0-only
 * Aureal Vortex 2 AU8830 playback support, adapted from the Linux ALSA
 * au88x0 driver. See COPYING and THIRD-PARTY-NOTICES.
 */

#include "AuVortex2Hardware.h"

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/audio/IOAudioStream.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/task.h>
#include <libkern/OSByteOrder.h>

namespace {

const UInt32 kRingBytes = 8192;
const UInt32 kPeriodBytes = 2048;
const UInt32 kPeriodCount = 4;
const UInt32 kCaptureDmaChannel = 1;
const UInt32 kCaptureLeftSource = 2;
const UInt32 kCaptureRightSource = 3;
const UInt32 kCaptureLeftMixerInput = 2;
const UInt32 kCaptureRightMixerInput = 3;
const UInt32 kCaptureLeftMixerOutput = 4;
const UInt32 kCaptureRightMixerOutput = 5;
const UInt32 kSPDIFLeftMixerOutput = 6;
const UInt32 kSPDIFRightMixerOutput = 7;
const UInt32 kSPDIFChannel = 0x14;
const UInt32 kSPDIFOutputOffset = 0x92;
const UInt32 kMinimumRegisterBytes = 0x29200;
const UInt64 kDmaAddressMask = 0xffffffffULL;

const UInt32 kAdbDmaStatus = 0x27e00;
const UInt32 kAdbDmaControl = 0x27a00;
const UInt32 kAdbDmaBufferConfig0 = 0x27800;
const UInt32 kAdbDmaBufferConfig1 = 0x27804;
const UInt32 kAdbDmaBufferBase = 0x27400;
const UInt32 kAdbDmaStart = 0x27c00;
const UInt32 kEngineControl = 0x27ae8;

const UInt32 kAdbSamplerateEnable = 0x28400;
const UInt32 kAdbRouteBase = 0x28000;
const UInt32 kAdbChannelBase = 0x282b4;
const UInt32 kAdbRouteCount = 173;
const UInt32 kAdbChannelCount = 24;

const UInt32 kMixerSample = 0x21c00;
const UInt32 kMixerEnableInput = 0x21a00;
const UInt32 kMixerInputVolumeCurrent = 0x20000;
const UInt32 kMixerOutputVolumeCurrent = 0x20800;
const UInt32 kMixerInputVolumeTarget = 0x21000;
const UInt32 kMixerOutputVolumeTarget = 0x21800;
const UInt32 kMixerChannelBase = 0x21e40;
const UInt32 kMixerRouteBase = 0x21e00;
const UInt32 kMixerRouteSize = 0x38;
const UInt32 kMixerSamplerateEnable = 0x21f00;

const UInt32 kSourceChannelBase = 0x26c40;
const UInt32 kSourceRouteBase = 0x26c00;
const UInt32 kSourceSamplerateEnable = 0x26cc0;
const UInt32 kSourceThrottle = 0x26cc4;
const UInt32 kSourceBufferSize = 0x26cc8;
const UInt32 kSourceConversionRatio = 0x26e40;
const UInt32 kSourceDrift0 = 0x26e80;
const UInt32 kSourceDrift1 = 0x26ec0;
const UInt32 kSourceDrift2 = 0x26f40;
const UInt32 kSourceU0 = 0x26e00;
const UInt32 kSourceU1 = 0x26f00;
const UInt32 kSourceU2 = 0x26f80;
const UInt32 kSourceData0 = 0x26000;

const UInt32 kAdbFifoControl = 0x16100;
const UInt32 kAdbFifoData = 0x14000;
const UInt32 kFifoSizeBits = 6;
const UInt32 kFifoSize = 1 << kFifoSizeBits;
const UInt32 kFifoReadOnly = 0x00000001;
const UInt32 kFifoValid = 0x00000010;
const UInt32 kFifoU0 = 0x00002000;
const UInt32 kFifoU1 = 0x00040000;
const UInt32 kFifoBits = 0x1c400000;

const UInt32 kCodecChannel = 0x29080;
const UInt32 kCodecControl = 0x29184;
const UInt32 kCodecIo = 0x29188;
const UInt32 kCodecEnable = 0x29190;
const UInt32 kCodecEnableAudio = 0x00003300;
const UInt32 kCodecEnableSPDIF = 0x000c0000;
const UInt32 kSPDIFSampleRate = 0x29194;
const UInt32 kSPDIFFlags = 0x2205c;
const UInt32 kSPDIFConfig0 = 0x291d0;
const UInt32 kSPDIFConfig1 = 0x291d4;
const UInt32 kIrqSource = 0x2a000;
const UInt32 kIrqStatus = 0x2919c;
const UInt32 kDeviceControl = 0x2a00c;

const UInt32 kMixerOutputOffset = 0x30;
const UInt32 kMixerInputOffset = 0x50;
const UInt32 kSourceOutputOffset = 0x20;
const UInt32 kSourceInputOffset = 0x40;
const UInt32 kCodecOutputOffset = 0x88;
const UInt32 kCodecInputOffset = 0x70;

const UInt32 kRouteMask = 0xffff;
const UInt32 kAddressMask = 0xff;
const UInt32 kSourceAddressShift = 8;

const UInt32 kDmaDirectionPlayback = 1 << 13;
const UInt32 kDmaFormatS16 = 8 << 14;
const UInt32 kAdbSubbufferMask = 0x00003000;
const UInt32 kAdbSubbufferShift = 12;
const UInt32 kAdbPositionMask = 0x00000fff;

const UInt32 kCodecWrite = 0x00800000;
const UInt32 kCodecAddressShift = 16;
const UInt32 kCodecAddressMask = 0x007f0000;
const UInt32 kCodecDataMask = 0x0000ffff;

const UInt32 kAc97MasterVolume = 0x02;
const UInt32 kAc97MicVolume = 0x0e;
const UInt32 kAc97PcmVolume = 0x18;
const UInt32 kAc97RecordSelect = 0x1a;
const UInt32 kAc97RecordGain = 0x1c;
const UInt16 kAc97MuteBit = 0x8000;
const UInt16 kAc97MicBoost20Db = 0x0040;
const UInt32 kAc97GeneralPurpose = 0x20;
const UInt32 kAc97ThreeDControl = 0x22;
const UInt32 kAc97Powerdown = 0x26;
const UInt32 kAc97VendorId1 = 0x7c;
const UInt32 kAc97VendorId2 = 0x7e;
const UInt16 kSigmaTelVendorId1 = 0x8384;
const UInt16 kSigmaTelSTAC9708VendorId2 = 0x7608;
const UInt16 kThreeDDepthMask = 0x000f;
const UInt16 kThreeDGeneralPurposeMask = 0x6000;

}

AuVortex2Hardware::AuVortex2Hardware()
	: pciDevice(0),
	  registerMap(0),
	  registers(0),
	  captureDmaMemory(0),
	  captureSampleBuffer(0),
	  captureDmaAddress(0),
	  captureDmaPrepared(false),
	  ready(false),
	  playbackRunning(false),
	  captureRunning(false),
	  fifoValid(false),
	  captureAvailable(false),
	  inputCodecReady(false),
	  outputVolume(100),
	  outputMuted(false),
	  inputVolume(50),
	  inputMuted(false),
	  threeDControlAvailable(false),
	  threeDEnabled(false),
	  spdifAvailable(false),
	  threeDOriginalSaved(false),
	  threeDOriginalControl(0),
	  threeDOriginalGeneralPurpose(0),
	  lastFrame(0),
	  playbackRoute(kAuVortex2PlaybackRouteNone)
{
}

AuVortex2Hardware::~AuVortex2Hardware()
{
	shutdown();
}

bool AuVortex2Hardware::initialize(IOService *provider)
{
	if (!mapDevice(provider)) {
		releaseResources();
		return false;
	}
	if (!allocateCaptureBuffer()) {
		IOLog("AuVortex2: microphone DMA buffer unavailable; output remains enabled\n");
	}

	if (!initializeChip() || !initializeAdbRoutes()) {
		restoreThreeDState();
		releaseResources();
		return false;
	}

	ready = true;
	return true;
}

bool AuVortex2Hardware::mapDevice(IOService *provider)
{
	IOPCIDevice *device = OSDynamicCast(IOPCIDevice, provider);
	if (device == 0 && provider != 0) {
		device = OSDynamicCast(IOPCIDevice, provider->getProvider());
	}
	if (device == 0) {
		return false;
	}

	device->retain();
	pciDevice = device;
	pciDevice->setMemoryEnable(true);
	pciDevice->setBusMasterEnable(true);

	registerMap = pciDevice->mapDeviceMemoryWithRegister(
		kIOPCIConfigBaseAddress0);
	if (registerMap == 0 ||
	    registerMap->getLength() < kMinimumRegisterBytes) {
		return false;
	}

	registers = (volatile UInt8 *)(uintptr_t)
		registerMap->getVirtualAddress();
	return registers != 0;
}

bool AuVortex2Hardware::attachOutputStream(
	IOAudioStream *stream, UInt8 *outputBuffer,
	IOPhysicalAddress outputAddress)
{
	if (!ready || stream == 0 || outputBuffer == 0 ||
	    outputAddress == 0 || outputAddress > kDmaAddressMask ||
	    (outputAddress & 0x0fff) != 0 ||
	    outputAddress + kRingBytes - 1 > kDmaAddressMask) {
		return false;
	}
	stream->setSampleBuffer(outputBuffer, kRingBytes);
	return true;
}

bool AuVortex2Hardware::attachInputStream(IOAudioStream *stream)
{
	if (!captureAvailable || stream == 0 || captureSampleBuffer == 0) {
		return false;
	}
	stream->setSampleBuffer(captureSampleBuffer, kRingBytes);
	return true;
}

bool AuVortex2Hardware::allocateCaptureBuffer()
{
	captureDmaMemory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
		kernel_task,
		(IODirection)(kIODirectionInOut | kIOMemoryPhysicallyContiguous),
		kRingBytes,
		kDmaAddressMask);
	if (captureDmaMemory == 0) {
		return false;
	}
	if (captureDmaMemory->prepare() != kIOReturnSuccess) {
		captureDmaMemory->release();
		captureDmaMemory = 0;
		return false;
	}
	captureDmaPrepared = true;

	captureSampleBuffer = (UInt8 *)captureDmaMemory->getBytesNoCopy();
	if (captureSampleBuffer == 0) {
		return false;
	}
	bzero(captureSampleBuffer, kRingBytes);

	IOByteCount contiguousLength = 0;
	IOPhysicalAddress physicalAddress =
		captureDmaMemory->getPhysicalSegment(0, &contiguousLength);
	if (physicalAddress == 0 || contiguousLength < kRingBytes ||
	    physicalAddress > kDmaAddressMask ||
	    (physicalAddress & 0x0fff) != 0 ||
	    physicalAddress + kRingBytes - 1 > kDmaAddressMask) {
		captureSampleBuffer = 0;
		return false;
	}
	for (UInt32 page = 0; page < kPeriodCount; ++page) {
		IOByteCount pageLength = 0;
		IOPhysicalAddress pageAddress =
			captureDmaMemory->getPhysicalSegment(
				page * kPeriodBytes, &pageLength);
		if (pageAddress != physicalAddress + page * kPeriodBytes ||
		    pageLength < kPeriodBytes) {
			captureSampleBuffer = 0;
			return false;
		}
	}
	captureDmaAddress = (UInt32)physicalAddress;
	return true;
}

bool AuVortex2Hardware::initializeChip()
{
	writeRegister(kDeviceControl, 0xffffffff);
	IOSleep(5);
	writeRegister(kDeviceControl,
		readRegister(kDeviceControl) & 0xffdfffff);
	IOSleep(5);
	writeRegister(kIrqSource, 0xffffffff);
	readRegister(kIrqStatus);

	for (UInt32 i = 0; i < 32; ++i) {
		writeRegister(kCodecChannel + (i << 2), (UInt32)(0 - i));
		IOSleep(2);
	}
	writeRegister(kCodecControl, 0x00a8);
	IOSleep(2);
	writeRegister(kCodecControl, 0x80a8);
	IOSleep(2);
	writeRegister(kCodecControl, 0x80e8);
	IOSleep(2);
	writeRegister(kCodecControl, 0x80a8);
	IOSleep(2);
	writeRegister(kCodecControl, 0x00a8);
	IOSleep(2);
	writeRegister(kCodecControl, 0x00e8);
	for (UInt32 j = 0; j < 32; ++j) {
		writeRegister(kCodecChannel + (j << 2), (UInt32)(0 - j));
		IOSleep(5);
	}
	writeRegister(kCodecControl, 0xe8);
	IOSleep(1);
	writeRegister(kCodecEnable,
		readRegister(kCodecEnable) | kCodecEnableAudio);

	writeRegister(kDeviceControl,
		readRegister(kDeviceControl) | 0x01000000);
	writeRegister(kEngineControl, 0);

	if (!initializeFifos() ||
	    !initializeMixer() ||
	    !initializeSourceBlocks()) {
		return false;
	}

	return initializeCodec();
}

bool AuVortex2Hardware::initializeCodec()
{
	// The Linux AC'97 layer unmutes these standard playback controls. This
	// minimal driver does it directly so the analog DAC is not left muted.
	if (!codecWrite(kAc97Powerdown, 0x0000) ||
	    !codecWrite(kAc97MasterVolume, 0x0000) ||
	    !codecWrite(kAc97PcmVolume, 0x0000)) {
		return false;
	}
	inputCodecReady = initializeInputCodec();
	if (!inputCodecReady) {
		IOLog("AuVortex2: microphone codec setup failed; output remains enabled\n");
	}
	if (!initializeThreeD()) {
		// 3D is optional: keep the known-working PCM path if this codec does
		// not support the tested SigmaTel analog enhancement registers.
		IOLog("AuVortex2: AC'97 3D Wide unavailable; PCM remains enabled\n");
	}
	return true;
}

bool AuVortex2Hardware::initializeInputCodec()
{
	if (!codecWrite((UInt16)kAc97RecordSelect, 0x0000) ||
	    !codecWrite((UInt16)kAc97MicVolume,
	                (UInt16)(kAc97MuteBit | kAc97MicBoost20Db)) ||
	    !codecWrite((UInt16)kAc97RecordGain, kAc97MuteBit)) {
		return false;
	}
	return applyInputGain();
}

bool AuVortex2Hardware::applyInputGain()
{
UInt16 gain;
	UInt16 recordGain;

	if (!inputCodecReady && ready) {
		return false;
	}
	// Keep the codec's analog mic-monitor path muted. Capture remains active
	// through Record Select and Record Gain, matching the tested DS-XG setup.
	if (!codecWrite((UInt16)kAc97MicVolume,
	                (UInt16)(kAc97MuteBit | kAc97MicBoost20Db)) ||
	    !codecWrite((UInt16)kAc97RecordSelect, 0x0000)) {
		return false;
	}
	if (inputMuted || inputVolume <= 0) {
		return codecWrite((UInt16)kAc97RecordGain, kAc97MuteBit);
	}

// AC'97 Record Gain increases with the register value. Keep zero as mute,
// and make the user-facing slider increase the hardware gain from 0 to 15.
gain = (UInt16)((inputVolume * 0x0f) / 100);
recordGain = (UInt16)((gain << 8) | gain);
	return codecWrite((UInt16)kAc97RecordGain, recordGain);
}

bool AuVortex2Hardware::initializeThreeD()
{
	UInt16 vendorId1 = 0;
	UInt16 vendorId2 = 0;
	UInt16 threeDControl = 0;
	UInt16 generalPurpose = 0;

	if (!codecRead((UInt16)kAc97VendorId1, &vendorId1) ||
	    !codecRead((UInt16)kAc97VendorId2, &vendorId2)) {
		IOLog("AuVortex2: AC'97 vendor ID read failed; skipping 3D Wide\n");
		return false;
	}
	if (vendorId1 != kSigmaTelVendorId1 ||
	    vendorId2 != kSigmaTelSTAC9708VendorId2) {
		IOLog("AuVortex2: 3D Wide skipped for AC'97 vendor %04x:%04x\n",
		      (unsigned)vendorId1, (unsigned)vendorId2);
		return false;
	}
	if (!codecRead((UInt16)kAc97ThreeDControl, &threeDControl) ||
	    !codecRead((UInt16)kAc97GeneralPurpose, &generalPurpose)) {
		IOLog("AuVortex2: AC'97 3D register read failed; skipping 3D Wide\n");
		return false;
	}

	threeDOriginalControl = threeDControl;
	threeDOriginalGeneralPurpose = generalPurpose;
	threeDOriginalSaved = true;
	threeDControlAvailable = true;
	if (!setThreeDEnabled(true)) {
		threeDControlAvailable = false;
		restoreThreeDState();
		return false;
	}
	return true;
}

bool AuVortex2Hardware::setThreeDEnabled(bool enabled)
{
	UInt16 oldThreeDControl = 0;
	UInt16 oldGeneralPurpose = 0;
	UInt16 expectedThreeDControl;
	UInt16 expectedGeneralPurpose;
	UInt16 readbackThreeDControl = 0;
	UInt16 readbackGeneralPurpose = 0;

	if (!threeDControlAvailable || !registers ||
	    !codecRead((UInt16)kAc97ThreeDControl, &oldThreeDControl) ||
	    !codecRead((UInt16)kAc97GeneralPurpose, &oldGeneralPurpose)) {
		return false;
	}

	expectedThreeDControl = enabled
		? (UInt16)((oldThreeDControl & (UInt16)~kThreeDDepthMask) |
		           kThreeDDepthMask)
		: (UInt16)(oldThreeDControl & (UInt16)~kThreeDDepthMask);
	expectedGeneralPurpose = enabled
		? (UInt16)(oldGeneralPurpose | kThreeDGeneralPurposeMask)
		: (UInt16)(oldGeneralPurpose &
		           (UInt16)~kThreeDGeneralPurposeMask);

	if (!codecWrite((UInt16)kAc97ThreeDControl, expectedThreeDControl) ||
	    !codecWrite((UInt16)kAc97GeneralPurpose, expectedGeneralPurpose) ||
	    !codecRead((UInt16)kAc97ThreeDControl, &readbackThreeDControl) ||
	    !codecRead((UInt16)kAc97GeneralPurpose, &readbackGeneralPurpose) ||
	    (readbackThreeDControl & kThreeDDepthMask) !=
	        (expectedThreeDControl & kThreeDDepthMask) ||
	    (readbackGeneralPurpose & kThreeDGeneralPurposeMask) !=
	        (expectedGeneralPurpose & kThreeDGeneralPurposeMask)) {
		(void)codecWrite((UInt16)kAc97ThreeDControl, oldThreeDControl);
		(void)codecWrite((UInt16)kAc97GeneralPurpose, oldGeneralPurpose);
		IOLog("AuVortex2: 3D Wide register check failed; previous values restored\n");
		return false;
	}

	threeDEnabled = enabled;
	IOLog("AuVortex2: 3D Wide %s (3D=%04x GP=%04x)\n",
	      enabled ? "enabled" : "disabled",
	      (unsigned)readbackThreeDControl,
	      (unsigned)readbackGeneralPurpose);
	return true;
}

bool AuVortex2Hardware::restoreThreeDState()
{
	bool controlRestored;
	bool generalPurposeRestored;

	if (!threeDOriginalSaved || !registers) {
		threeDControlAvailable = false;
		threeDOriginalSaved = false;
		return true;
	}

	controlRestored =
		codecWrite((UInt16)kAc97ThreeDControl, threeDOriginalControl);
	generalPurposeRestored =
		codecWrite((UInt16)kAc97GeneralPurpose,
		           threeDOriginalGeneralPurpose);
	threeDControlAvailable = false;
	threeDEnabled = false;
	threeDOriginalSaved = false;
	if (!controlRestored || !generalPurposeRestored) {
		IOLog("AuVortex2: could not restore prior AC'97 3D register values\n");
		return false;
	}
	return true;
}

bool AuVortex2Hardware::initializeMixer()
{
	for (UInt32 i = 0; i < 0x60; ++i) {
		writeRegister(kMixerSample + (i << 2), 0);
	}
	for (UInt32 j = 0; j < 0x80; ++j) {
		writeRegister(kMixerEnableInput + (j << 2), 0);
	}
	for (UInt32 k = 0; k < 0x200; ++k) {
		writeRegister(kMixerInputVolumeTarget + (k << 2), 0x80);
		writeRegister(kMixerInputVolumeCurrent + (k << 2), 0x80);
	}
	for (UInt32 m = 0; m < 0x10; ++m) {
		writeRegister(kMixerOutputVolumeTarget + (m << 2), 0x80);
		writeRegister(kMixerOutputVolumeCurrent + (m << 2), 0x80);
	}
	for (UInt32 n = 0; n < kMixerRouteSize; ++n) {
		writeRegister(kMixerRouteBase + (n << 2), 0);
	}
	writeRegister(kMixerSamplerateEnable, 0);
	return true;
}

bool AuVortex2Hardware::initializeSourceBlocks()
{
	writeRegister(kSourceBufferSize, 0x1ff);
	for (UInt32 i = 0; i < 0x10; ++i) {
		writeRegister(kSourceRouteBase + (i << 2), 0);
	}
	for (UInt32 j = 0; j < 0x16; ++j) {
		writeRegister(kSourceChannelBase + (j << 2), 0);
	}
	writeRegister(kSourceSamplerateEnable, 0);
	writeRegister(kSourceThrottle, 0);
	return true;
}

bool AuVortex2Hardware::initializeFifos()
{
	for (UInt32 fifo = 0; fifo < 0x20; ++fifo) {
		writeRegister(kAdbFifoControl + (fifo << 2), kFifoU0 | kFifoU1);
		clearAdbFifo(fifo);
	}
	writeRegister(0x17008, 0x61);
	return true;
}

bool AuVortex2Hardware::initializeAdbRoutes()
{
	writeRegister(kAdbSamplerateEnable, 0);
	for (UInt32 i = 0; i < kAdbRouteCount; ++i) {
		writeRegister(kAdbRouteBase + (i << 2),
			readRegister(kAdbRouteBase + (i << 2)) | kRouteMask);
	}
	for (UInt32 j = 0; j < kAdbChannelCount; ++j) {
		writeRegister(kAdbChannelBase + (j << 2),
			readRegister(kAdbChannelBase + (j << 2)) | kRouteMask);
	}

	// Stereo PCM path: ADB DMA 0 -> SRC 0/1 -> mixer input 0/1 ->
	// mixer output 0/1 -> the AU8830 analog codec outputs.
	if (!configureSource(0, 44100, true) ||
	    !configureSource(1, 44100, true) ||
	    !addAdbRoute(1, 0, kSourceInputOffset) ||
	    !addAdbRoute(1, 0, kSourceInputOffset + 1) ||
	    !addAdbRoute(0x11, kSourceOutputOffset,
			kMixerInputOffset) ||
	    !addAdbRoute(0x11, kSourceOutputOffset + 1,
			kMixerInputOffset + 1) ||
	    !addAdbRoute(0x11, kMixerOutputOffset,
			kCodecOutputOffset) ||
	    !addAdbRoute(0x11, kMixerOutputOffset + 1,
			kCodecOutputOffset + 1)) {
		return false;
	}

	enableMixerInput(0, 0);
	enableMixerInput(1, 1);
	setMixerOutputVolume(0, 0x08);
	setMixerOutputVolume(1, 0x08);
	setOutputVolume(outputVolume);

	captureAvailable = captureDmaMemory != 0 &&
	                   captureSampleBuffer != 0 &&
	                   captureDmaAddress != 0 &&
	                   inputCodecReady && initializeCaptureRoute();
	if (!captureAvailable) {
		IOLog("AuVortex2: microphone capture unavailable; output remains enabled\n");
	}
	spdifAvailable =
		addAdbRoute(kSPDIFChannel, kMixerOutputOffset + kSPDIFLeftMixerOutput,
		            kSPDIFOutputOffset) &&
		addAdbRoute(kSPDIFChannel, kMixerOutputOffset + kSPDIFRightMixerOutput,
		            kSPDIFOutputOffset + 1);
	if (spdifAvailable) {
		enableMixerInput(kSPDIFLeftMixerOutput, 0);
		enableMixerInput(kSPDIFRightMixerOutput, 1);
		setMixerOutputVolume(kSPDIFLeftMixerOutput, 0x80);
		setMixerOutputVolume(kSPDIFRightMixerOutput, 0x80);
		spdifAvailable = initializeSPDIF();
	}
	if (!spdifAvailable) {
		IOLog("AuVortex2: S/PDIF setup failed; analog output remains enabled\n");
	}
	playbackRoute = kAuVortex2PlaybackRouteNone;
	applyPlaybackRouteVolumes();
	return true;
}

bool AuVortex2Hardware::initializeCaptureRoute()
{
	if (!configureSource(kCaptureLeftSource, 44100, false) ||
	    !configureSource(kCaptureRightSource, 44100, false) ||
	    !addAdbRoute(0x11, kCodecInputOffset,
	                 kMixerInputOffset + kCaptureLeftMixerInput) ||
	    !addAdbRoute(0x11, kCodecInputOffset + 1,
	                 kMixerInputOffset + kCaptureRightMixerInput) ||
	    !addAdbRoute(0x11, kMixerOutputOffset + kCaptureLeftMixerOutput,
	                 kSourceInputOffset + kCaptureLeftSource) ||
	    !addAdbRoute(0x11, kMixerOutputOffset + kCaptureRightMixerOutput,
	                 kSourceInputOffset + kCaptureRightSource) ||
	    !addAdbRoute(3, kSourceOutputOffset + kCaptureLeftSource,
	                 kCaptureDmaChannel) ||
	    !addAdbRoute(3, kSourceOutputOffset + kCaptureRightSource,
	                 kCaptureDmaChannel + 0x20)) {
		return false;
	}

	enableMixerInput(kCaptureLeftMixerOutput, kCaptureLeftMixerInput);
	enableMixerInput(kCaptureRightMixerOutput, kCaptureRightMixerInput);
	setMixerInputVolume(kCaptureLeftMixerOutput,
	                    kCaptureLeftMixerInput, 0x08);
	setMixerInputVolume(kCaptureRightMixerOutput,
	                    kCaptureRightMixerInput, 0x08);
	setMixerOutputVolume(kCaptureLeftMixerOutput, 0x08);
	setMixerOutputVolume(kCaptureRightMixerOutput, 0x08);
	return true;
}

bool AuVortex2Hardware::initializeSPDIF()
{
	if (registers == 0) {
		return false;
	}
	writeRegister(kSPDIFFlags, readRegister(kSPDIFFlags) & 0xfff3fffd);
	for (UInt32 i = 0; i < 11; ++i) {
		writeRegister(kSPDIFConfig1 + (i << 2), 0);
	}
	writeRegister(kCodecEnable,
		readRegister(kCodecEnable) | kCodecEnableSPDIF);

	UInt32 sampleRateWord = 48000 | 0x8c;
	const UInt32 channelStatus = 0x02000000;
	sampleRateWord |= 2;
	sampleRateWord &= ~1U;
	writeRegister(kSPDIFConfig0, channelStatus & 0xffff);
	writeRegister(kSPDIFConfig1, channelStatus >> 16);
	writeRegister(kSPDIFSampleRate, sampleRateWord);
	return true;
}

bool AuVortex2Hardware::configureSource(
	UInt32 source, UInt32 sampleRate, bool playback)
{
	if (source >= 0x10 || sampleRate == 0) {
		return false;
	}

	UInt32 ratio = playback
		? (UInt32)((((UInt64)sampleRate << 15) / 48000 + 1) / 2)
		: (UInt32)((((UInt64)48000 << 15) / sampleRate + 1) / 2);
	for (UInt32 i = 0; i < 32; ++i) {
		writeRegister(kSourceData0 + (source << 7) + (i << 2), 0);
	}
	writeRegister(0x26800 + (source << 3), 0);
	writeRegister(0x26804 + (source << 3), 0);
	writeRegister(kSourceDrift0 + (source << 2), 0);
	writeRegister(kSourceDrift1 + (source << 2), 0);
	writeRegister(kSourceDrift2 + (source << 2), 1);

	UInt32 throttle = readRegister(kSourceThrottle);
	if (playback) {
		throttle |= (1 << source);
	} else {
		throttle &= ~(1 << source);
	}
	writeRegister(kSourceThrottle, throttle);
	UInt32 u0 = 0x200 | (0x0c << 4) | source;
	writeRegister(kSourceU0 + (source << 2), u0);

	bool ratioSet = false;
	for (UInt32 attempt = 0; attempt < 10; ++attempt) {
		writeRegister(kSourceConversionRatio + (source << 2), ratio);
		if (readRegister(kSourceConversionRatio + (source << 2)) == ratio) {
			ratioSet = true;
			break;
		}
	}
	if (!ratioSet) {
		return false;
	}
	writeRegister(kSourceU1 + (source << 2), 0);
	writeRegister(kSourceU2 + (source << 2),
		(1 << 17) | (playback ? (1 << 16) : 0) |
		(playback ? (0x0f << 8) : (0x0c << 8)) |
		(playback ? 0 : 0x0f));
	return true;
}

bool AuVortex2Hardware::addAdbRoute(
	UInt32 channel, UInt32 source, UInt32 destination)
{
	if (channel >= kAdbChannelCount ||
	    source > kAddressMask || destination > kAddressMask) {
		return false;
	}

	UInt32 route = ((source & kAddressMask) << kSourceAddressShift) |
		(destination & kAddressMask);
	writeRegister(kAdbRouteBase +
		((route & kAddressMask) << 2), kRouteMask);

	UInt32 channelAddress = kAdbChannelBase + (channel << 2);
	UInt32 current = readRegister(channelAddress) & kAddressMask;
	if (current == kAddressMask) {
		writeRegister(channelAddress, route);
		writeRegister(kAdbSamplerateEnable,
			readRegister(kAdbSamplerateEnable) | (1 << channel));
	} else {
		UInt32 previous = current;
		UInt32 count = 0;
		while (current != kAddressMask && count++ < kAdbRouteCount) {
			previous = current;
			current = readRegister(kAdbRouteBase + (current << 2)) &
				kAddressMask;
		}
		if (current != kAddressMask) {
			return false;
		}
		writeRegister(kAdbRouteBase + (previous << 2), route);
	}

	if (source >= kSourceOutputOffset &&
	    source < kSourceOutputOffset + 0x10) {
		return addSourceChannel(source - kSourceOutputOffset, channel);
	}
	if (source >= kMixerOutputOffset &&
	    source < kMixerOutputOffset + 0x10) {
		return addMixerChannel(source - kMixerOutputOffset, channel);
	}
	return true;
}

bool AuVortex2Hardware::addSourceChannel(UInt32 source, UInt32 channel)
{
	UInt32 enabled = readRegister(kSourceSamplerateEnable);
	if ((enabled & (1 << channel)) == 0) {
		writeRegister(kSourceChannelBase + (channel << 2), source);
		writeRegister(kSourceSamplerateEnable, enabled | (1 << channel));
		return true;
	}

	UInt32 previous = kSourceChannelBase + (channel << 2);
	UInt32 value = readRegister(previous);
	UInt32 count = 0;
	while (value & 0x10) {
		previous = kSourceRouteBase + ((value & 0x0f) << 2);
		value = readRegister(previous);
		if (++count > 0x0f) {
			return false;
		}
	}
	writeRegister(kSourceRouteBase + ((value & 0x0f) << 2), source);
	writeRegister(previous, (value & 0x0f) | 0x10);
	return true;
}

bool AuVortex2Hardware::addMixerChannel(UInt32 mix, UInt32 channel)
{
	UInt32 enabled = readRegister(kMixerSamplerateEnable);
	if ((enabled & (1 << channel)) == 0) {
		writeRegister(kMixerChannelBase + (channel << 2), mix);
		writeRegister(kMixerSamplerateEnable, enabled | (1 << channel));
		return true;
	}

	UInt32 previous = kMixerChannelBase + (channel << 2);
	UInt32 value = readRegister(previous);
	UInt32 count = 0;
	while (value & 0x10) {
		previous = kMixerRouteBase + ((value & 0x0f) << 2);
		value = readRegister(previous);
		if (++count > 0x0f) {
			return false;
		}
	}
	writeRegister(kMixerRouteBase + ((value & 0x0f) << 2), mix);
	writeRegister(previous, (value & 0x0f) | 0x10);
	return true;
}

void AuVortex2Hardware::setMixerInputVolume(
	UInt32 mix, UInt32 input, UInt8 volume)
{
	UInt32 address = ((mix << 5) + input) << 2;
	writeRegister(kMixerInputVolumeTarget + address, volume);
	UInt32 current = readRegister(kMixerInputVolumeCurrent + address);
	if (current == 0x80 || volume == 0x80) {
		writeRegister(kMixerInputVolumeCurrent + address, volume);
	}
}

void AuVortex2Hardware::setMixerOutputVolume(UInt32 mix, UInt8 volume)
{
	UInt32 address = mix << 2;
	writeRegister(kMixerOutputVolumeTarget + address, volume);
	UInt32 current = readRegister(kMixerOutputVolumeCurrent + address);
	if (current == 0x80 || volume == 0x80) {
		writeRegister(kMixerOutputVolumeCurrent + address, volume);
	}
}

void AuVortex2Hardware::enableMixerInput(UInt32 mix, UInt32 input)
{
	setMixerInputVolume(mix, input, 0x80);
	UInt32 registerOffset = ((mix << 3) + (input >> 2)) << 2;
	UInt32 mask = 1 << (input & 3);
	UInt32 value = readRegister(kMixerEnableInput + registerOffset);
	value &= ~mask;
	writeRegister(kMixerInputVolumeCurrent +
		(((mix << 5) + input) << 2), 0x80);
	writeRegister(kMixerSample + (input << 2), 0);
	writeRegister(kMixerSample + 4 + (input << 2), 0);
	writeRegister(kMixerEnableInput + registerOffset, value | mask);
}

void AuVortex2Hardware::setOutputVolume(SInt32 value)
{
	if (value < 0) {
		value = 0;
	} else if (value > 100) {
		value = 100;
	}
	outputVolume = value;
	applyPlaybackRouteVolumes();
}

void AuVortex2Hardware::applyPlaybackRouteVolumes()
{
	UInt8 analogVolume = 0x80;
	UInt8 digitalVolume = 0x80;
	if (playbackRoute == kAuVortex2PlaybackRouteAnalog &&
	    !outputMuted && outputVolume > 0) {
		const SInt32 signedVolume =
			-80 + ((outputVolume * 80) / 100);
		analogVolume = (UInt8)(SInt8)signedVolume;
	}
	if (playbackRoute == kAuVortex2PlaybackRouteSPDIF) {
		digitalVolume = 0;
	}
	setMixerInputVolume(0, 0, analogVolume);
	setMixerInputVolume(1, 1, analogVolume);
	setMixerInputVolume(kSPDIFLeftMixerOutput, 0, digitalVolume);
	setMixerInputVolume(kSPDIFRightMixerOutput, 1, digitalVolume);
}

void AuVortex2Hardware::setOutputMute(bool muted)
{
	outputMuted = muted;
	applyPlaybackRouteVolumes();
}

bool AuVortex2Hardware::setPlaybackRoute(AuVortex2PlaybackRoute route)
{
	if (!ready ||
	    (route != kAuVortex2PlaybackRouteNone &&
	     route != kAuVortex2PlaybackRouteAnalog &&
	     route != kAuVortex2PlaybackRouteSPDIF) ||
	    (route == kAuVortex2PlaybackRouteSPDIF && !spdifAvailable)) {
		return false;
	}
	if (route == kAuVortex2PlaybackRouteAnalog &&
	    (!configureSource(0, 44100, true) ||
	     !configureSource(1, 44100, true))) {
		return false;
	}
	if (route == kAuVortex2PlaybackRouteSPDIF &&
	    (!configureSource(0, 48000, true) ||
	     !configureSource(1, 48000, true))) {
		return false;
	}
	playbackRoute = route;
	applyPlaybackRouteVolumes();
	return true;
}

bool AuVortex2Hardware::setInputVolume(SInt32 value)
{
	if (!inputCodecReady || !captureAvailable) {
		return false;
	}
	if (value < 0) {
		value = 0;
	} else if (value > 100) {
		value = 100;
	}
	const SInt32 oldValue = inputVolume;
	inputVolume = value;
	if (!applyInputGain()) {
		inputVolume = oldValue;
		return false;
	}
	return true;
}

bool AuVortex2Hardware::setInputMute(bool muted)
{
	if (!inputCodecReady || !captureAvailable) {
		return false;
	}
	const bool oldValue = inputMuted;
	inputMuted = muted;
	if (!applyInputGain()) {
		inputMuted = oldValue;
		return false;
	}
	return true;
}

void AuVortex2Hardware::clearAdbFifo(UInt32 fifo)
{
	for (SInt32 entry = (SInt32)kFifoSize - 1; entry >= 0; --entry) {
		UInt32 offset = (((fifo << kFifoSizeBits) + (UInt32)entry) << 2);
		writeRegister(kAdbFifoData + offset, 0);
	}
}

void AuVortex2Hardware::setAdbFifo(
	UInt32 fifo, bool stereo, bool valid, bool empty)
{
	UInt32 offset = kAdbFifoControl + (fifo << 2);
	UInt32 control = 0;
	UInt32 attempts = 0;
	do {
		control = readRegister(offset);
		if (++attempts > 3000) {
			return;
		}
	} while (control & kFifoReadOnly);

	if (valid) {
		if ((control & kFifoValid) == 0) {
			clearAdbFifo(fifo);
			control = (2 << 12);
			control = (control & ~0x2) | ((stereo ? 1U : 0U) << 1);
			control = (control & ~0x0c);
			control = (control & ~kFifoValid) | kFifoValid;
			control |= kFifoU1;
			control = (control & ~0x20) | (empty ? 0x20 : 0);
		}
	} else if (control & kFifoValid) {
		control = (control & 0xe7ffffef) | kFifoBits;
	} else {
		clearAdbFifo(fifo);
	}

	writeRegister(offset, control);
	readRegister(offset);
}

bool AuVortex2Hardware::startPlayback(IOPhysicalAddress outputAddress)
{
	if (!ready || playbackRunning || outputAddress == 0 ||
	    outputAddress > kDmaAddressMask ||
	    (outputAddress & 0x0fff) != 0 ||
	    outputAddress + kRingBytes - 1 > kDmaAddressMask) {
		return false;
	}

	const UInt32 pageSizeMinusOne = kPeriodBytes - 1;
	UInt32 config0 =
		0x80000000 | 0x40000000 | (pageSizeMinusOne << 12);
	config0 |= 0x12000000;
	config0 |= 0x88000000 | 0x44000000 | 0x10000000 |
		pageSizeMinusOne;
	UInt32 config1 =
		0x88000000 | 0x44000000 | 0x30000000 |
		pageSizeMinusOne;
	config1 |= 0x80000000 | 0x40000000 |
		(pageSizeMinusOne << 12);

	for (UInt32 page = 0; page < kPeriodCount; ++page) {
		writeRegister(kAdbDmaBufferBase + (page << 2),
			(UInt32)outputAddress + page * kPeriodBytes);
	}
	writeRegister(kAdbDmaBufferConfig0, config0);
	writeRegister(kAdbDmaBufferConfig1, config1);
	writeRegister(kAdbDmaControl,
		kDmaDirectionPlayback | kDmaFormatS16);
	readRegister(kAdbDmaControl);
	writeRegister(kAdbDmaStart, 0);

	setAdbFifo(0, true, true, true);
	fifoValid = true;
	playbackRunning = true;
	lastFrame = 0;
	return true;
}

void AuVortex2Hardware::stopPlayback()
{
	if (playbackRunning && fifoValid && registers != 0) {
		setAdbFifo(0, true, false, false);
	}
	playbackRunning = false;
	fifoValid = false;
}

bool AuVortex2Hardware::startCapture()
{
	if (!ready || !captureAvailable || captureSampleBuffer == 0 ||
	    captureDmaAddress == 0 || captureRunning) {
		return false;
	}

	const UInt32 channelOffset = kCaptureDmaChannel << 2;
	const UInt32 bufferOffset = kCaptureDmaChannel << 4;
	const UInt32 configOffset = kCaptureDmaChannel << 3;
	const UInt32 pageSizeMinusOne = kPeriodBytes - 1;
	UInt32 config0 =
		0x80000000 | 0x40000000 | (pageSizeMinusOne << 12);
	config0 |= 0x12000000;
	config0 |= 0x88000000 | 0x44000000 | 0x10000000 |
		pageSizeMinusOne;
	UInt32 config1 =
		0x88000000 | 0x44000000 | 0x30000000 |
		pageSizeMinusOne;
	config1 |= 0x80000000 | 0x40000000 |
		(pageSizeMinusOne << 12);

	for (UInt32 page = 0; page < kPeriodCount; ++page) {
		writeRegister(kAdbDmaBufferBase + bufferOffset + (page << 2),
			captureDmaAddress + page * kPeriodBytes);
	}
	writeRegister(kAdbDmaBufferConfig0 + configOffset, config0);
	writeRegister(kAdbDmaBufferConfig1 + configOffset, config1);
	writeRegister(kAdbDmaControl + channelOffset, kDmaFormatS16);
	(void)readRegister(kAdbDmaControl + channelOffset);
	writeRegister(kAdbDmaStart + channelOffset, 0);

	setAdbFifo(kCaptureDmaChannel, true, true, true);
	captureRunning = true;
	return true;
}

void AuVortex2Hardware::stopCapture()
{
	if (captureRunning && registers != 0) {
		setAdbFifo(kCaptureDmaChannel, true, false, false);
	}
	captureRunning = false;
}

UInt32 AuVortex2Hardware::currentSampleFrame(bool *wrapped)
{
	if (wrapped != 0) {
		*wrapped = false;
	}
	if (!ready || !playbackRunning) {
		return 0;
	}

	UInt32 status = readRegister(kAdbDmaStatus);
	UInt32 page = (status & kAdbSubbufferMask) >> kAdbSubbufferShift;
	UInt32 byteOffset = status & kAdbPositionMask;
	byteOffset &= (kPeriodBytes - 1);
	UInt32 frame = ((page * kPeriodBytes) + byteOffset) >> 2;
	frame %= (kRingBytes >> 2);

	if (wrapped != 0 && frame < lastFrame) {
		*wrapped = true;
	}
	lastFrame = frame;
	return frame;
}

bool AuVortex2Hardware::waitForCodec()
{
	for (UInt32 attempt = 0; attempt < 1000; ++attempt) {
		if (readRegister(kCodecControl) & 0x100) {
			return true;
		}
		IODelay(100);
	}
	return false;
}

bool AuVortex2Hardware::codecWrite(UInt16 address, UInt16 value)
{
	if (!waitForCodec()) {
		return false;
	}
	UInt32 command =
		(((UInt32)address << kCodecAddressShift) & kCodecAddressMask) |
		((UInt32)value & kCodecDataMask) | kCodecWrite;
	writeRegister(kCodecIo, command);
	readRegister(kCodecIo);
	return true;
}

bool AuVortex2Hardware::codecRead(UInt16 address, UInt16 *value)
{
	UInt32 data;
	UInt32 encodedAddress;

	if (value == 0 || !waitForCodec()) {
		return false;
	}
	encodedAddress =
		(((UInt32)address << kCodecAddressShift) & kCodecAddressMask);
	writeRegister(kCodecIo, encodedAddress);
	for (UInt32 attempt = 0; attempt < 1000; ++attempt) {
		IODelay(100);
		data = readRegister(kCodecIo);
		if ((data & kCodecAddressMask) == encodedAddress) {
			*value = (UInt16)(data & kCodecDataMask);
			return true;
		}
	}
	return false;
}

void AuVortex2Hardware::writeRegister(UInt32 offset, UInt32 value)
{
	if (registers != 0) {
		OSWriteLittleInt32((void *)registers, offset, value);
	}
}

UInt32 AuVortex2Hardware::readRegister(UInt32 offset)
{
	if (registers == 0) {
		return 0xffffffff;
	}
	return OSReadLittleInt32((const void *)registers, offset);
}

void AuVortex2Hardware::shutdown()
{
	stopCapture();
	stopPlayback();
	(void)restoreThreeDState();
	ready = false;
	releaseResources();
}

void AuVortex2Hardware::releaseResources()
{
	if (pciDevice != 0) {
		// Do not free the DMA ring while the PCI function can still bus-master.
		pciDevice->setBusMasterEnable(false);
	}

	if (captureDmaMemory != 0) {
		if (captureDmaPrepared) {
			captureDmaMemory->complete();
		}
		captureDmaMemory->release();
		captureDmaMemory = 0;
	}
	captureDmaPrepared = false;
	captureSampleBuffer = 0;

	if (registerMap != 0) {
		registerMap->release();
		registerMap = 0;
	}
	registers = 0;

	if (pciDevice != 0) {
		pciDevice->setMemoryEnable(false);
		pciDevice->release();
		pciDevice = 0;
	}
	captureDmaAddress = 0;
}
