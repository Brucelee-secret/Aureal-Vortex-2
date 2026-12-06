// SPDX-License-Identifier: GPL-2.0-only

#include "AuVortex2Device.h"
#include "AuVortex2Engine.h"
#include "AuVortex2Hardware.h"

#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>

OSDefineMetaClassAndStructors(AuVortex2Device, IOAudioDevice)

bool AuVortex2Device::init(OSDictionary *properties)
{
	if (!IOAudioDevice::init(properties)) {
		return false;
	}
	hardware = new AuVortex2Hardware;
	activeOutputEngine = 0;
	outputLock = IOLockAlloc();
	outputTransition = false;
	if (hardware == 0 || outputLock == 0) {
		if (hardware != 0) {
			delete hardware;
			hardware = 0;
		}
		if (outputLock != 0) {
			IOLockFree(outputLock);
			outputLock = 0;
		}
		return false;
	}
	return true;
}

bool AuVortex2Device::initHardware(IOService *provider)
{
	if (!IOAudioDevice::initHardware(provider)) {
		return false;
	}

	if (OSDynamicCast(IOPCIDevice, provider) == 0) {
		return false;
	}
	if (hardware == 0 || !hardware->initialize(provider)) {
		IOLog("AuVortex2: shared hardware initialization failed\n");
		return false;
	}

	// These are the device strings consumed by CoreAudio/HAL.
	setDeviceName("Aureal Vortex 2");
	setDeviceShortName("Vortex 2");
	setManufacturerName("Aureal");

	if (!activateOutputEngine(false)) {
		IOLog("AuVortex2: analog audio engine activation failed\n");
		return false;
	}
	if (!hardware->isSPDIFAvailable()) {
		IOLog("AuVortex2: S/PDIF hardware route unavailable; analog remains enabled\n");
	} else if (activateOutputEngine(true)) {
		IOLog("AuVortex2: separate 48 kHz S/PDIF output registered\n");
	} else {
		IOLog("AuVortex2: S/PDIF endpoint unavailable; analog remains enabled\n");
	}

	registerService();
	return true;
}

bool AuVortex2Device::activateOutputEngine(bool digitalOutput)
{
	AuVortex2Engine *engine = new AuVortex2Engine;
	if (engine == 0) {
		return false;
	}
	if (!engine->initForDevice(this, hardware, digitalOutput)) {
		engine->release();
		return false;
	}
	IOReturn result = activateAudioEngine(engine);
	engine->release();
	return result == kIOReturnSuccess;
}

IOReturn AuVortex2Device::startOutputEngine(
	AuVortex2Engine *engine, bool digitalOutput)
{
	AuVortex2Engine *other = 0;
	IOReturn result;
	bool started;

	if (engine == 0 || hardware == 0 || outputLock == 0 ||
	    !hardware->isReady()) {
		return kIOReturnNotReady;
	}
	IOLockLock(outputLock);
	if (outputTransition) {
		IOLockUnlock(outputLock);
		return kIOReturnBusy;
	}
	if (activeOutputEngine == engine && engine->outputRunning) {
		IOLockUnlock(outputLock);
		return kIOReturnSuccess;
	}
	outputTransition = true;
	other = activeOutputEngine;
	IOLockUnlock(outputLock);

	if (other != 0 && other != engine) {
		result = other->stopAudioEngine();
		if (result != kIOReturnSuccess) {
			IOLockLock(outputLock);
			outputTransition = false;
			IOLockUnlock(outputLock);
			IOLog("AuVortex2: previous output engine could not stop: 0x%08x\n",
			      (unsigned)result);
			return result;
		}
	}

	IOLockLock(outputLock);
	if (activeOutputEngine != 0 && activeOutputEngine != engine) {
		outputTransition = false;
		IOLockUnlock(outputLock);
		return kIOReturnBusy;
	}
	activeOutputEngine = engine;
	engine->outputRunning = true;
	IOLockUnlock(outputLock);

	started = hardware->setPlaybackRoute(
		digitalOutput ? kAuVortex2PlaybackRouteSPDIF :
		                kAuVortex2PlaybackRouteAnalog) &&
	          hardware->startPlayback(engine->outputDmaAddress);
	if (started && !digitalOutput && hardware->isInputAvailable() &&
	    !hardware->startCapture()) {
		IOLog("AuVortex2: mic capture failed to start; playback continues\n");
	}
	if (!started) {
		hardware->stopCapture();
		hardware->stopPlayback();
		hardware->setPlaybackRoute(kAuVortex2PlaybackRouteNone);
		IOLockLock(outputLock);
		if (activeOutputEngine == engine) {
			activeOutputEngine = 0;
		}
		engine->outputRunning = false;
		outputTransition = false;
		IOLockUnlock(outputLock);
		return kIOReturnError;
	}
	IOLog("AuVortex2: output started in %s mode; mic capture %s\n",
	      digitalOutput ? "S/PDIF" : "analog",
	      digitalOutput ? "stopped" : "running");

	IOLockLock(outputLock);
	outputTransition = false;
	IOLockUnlock(outputLock);
	return kIOReturnSuccess;
}

IOReturn AuVortex2Device::stopOutputEngine(AuVortex2Engine *engine)
{
	bool ownsTransition;
	bool wasDigital;

	if (engine == 0 || outputLock == 0) {
		return kIOReturnSuccess;
	}
	IOLockLock(outputLock);
	if (activeOutputEngine != engine || !engine->outputRunning) {
		engine->outputRunning = false;
		IOLockUnlock(outputLock);
		return kIOReturnSuccess;
	}
	ownsTransition = !outputTransition;
	if (ownsTransition) {
		outputTransition = true;
	}
	wasDigital = engine->digitalOutput;
	engine->outputRunning = false;
	IOLockUnlock(outputLock);

	if (hardware != 0) {
		if (!wasDigital) {
			hardware->stopCapture();
		}
		hardware->stopPlayback();
		if (!hardware->setPlaybackRoute(kAuVortex2PlaybackRouteNone)) {
			IOLog("AuVortex2: failed to mute playback route on stop\n");
		}
	}
	IOLog("AuVortex2: output stopped; capture %s\n",
	      wasDigital ? "unchanged" : "stopped");

	IOLockLock(outputLock);
	if (activeOutputEngine == engine) {
		activeOutputEngine = 0;
	}
	if (ownsTransition) {
		outputTransition = false;
	}
	IOLockUnlock(outputLock);
	return kIOReturnSuccess;
}

void AuVortex2Device::free()
{
	AuVortex2Engine *active = 0;
	if (outputLock != 0) {
		IOLockLock(outputLock);
		active = activeOutputEngine;
		if (active != 0) {
			active->retain();
		}
		IOLockUnlock(outputLock);
	}
	if (active != 0) {
		active->stopAudioEngine();
		active->release();
	}

	IOAudioDevice::free();
	if (hardware != 0) {
		hardware->shutdown();
		delete hardware;
		hardware = 0;
	}
	if (outputLock != 0) {
		IOLockFree(outputLock);
		outputLock = 0;
	}
	activeOutputEngine = 0;
}
