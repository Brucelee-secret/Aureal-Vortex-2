// SPDX-License-Identifier: GPL-2.0-only

#ifndef AUVORTEX2_DEVICE_H
#define AUVORTEX2_DEVICE_H

#include <IOKit/audio/IOAudioDevice.h>
#include <IOKit/IOLocks.h>

class AuVortex2Engine;
class AuVortex2Hardware;

class AuVortex2Device : public IOAudioDevice
{
	OSDeclareDefaultStructors(AuVortex2Device)
	friend class AuVortex2Engine;

private:
	AuVortex2Hardware *hardware;
	AuVortex2Engine *activeOutputEngine;
	IOLock *outputLock;
	bool outputTransition;
	IOReturn startOutputEngine(AuVortex2Engine *engine,
	                           bool digitalOutput);
	IOReturn stopOutputEngine(AuVortex2Engine *engine);
	bool activateOutputEngine(bool digitalOutput);

public:
	virtual bool init(OSDictionary *properties = 0);
	virtual bool initHardware(IOService *provider);
	virtual void free();
};

#endif
