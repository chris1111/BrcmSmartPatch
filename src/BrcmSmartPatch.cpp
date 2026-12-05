/*
 * BrcmSmartPatch - firmware loader for Broadcom USB Bluetooth controllers
 * (same device list and firmwares as BrcmPatchRAM3 + BrcmFirmwareData 2.6.9,
 * see tools/gen_firmwares.py) - replaces BrcmPatchRAM3 + BrcmFirmwareData.
 *
 * Problem it targets: after a shutdown (cold boot) the chip starts from ROM
 * and the firmware upload fails; after a restart the chip still has the
 * patch in RAM and Bluetooth works.
 *
 * What it does:
 *  1. Uploads the embedded firmware over HCI, waiting/retrying until the
 *     controller answers (cold boot: it may not be ready at enumeration).
 *  2. Confirms the controller answers after Launch_RAM.
 *  3. Success: resets the USB port once, so macOS re-enumerates a patched
 *     chip - the same state as after a restart. The new instance only hands
 *     the device over (setConfiguration with interface matching).
 *     Any later enumeration (wake from sleep...) uploads again.
 *  4. Failure: resets the USB port and tries again, max 3 times per boot.
 *
 * Kill switch: boot-arg  -bsmoff  (driver does nothing).
 * Logs:        log show --last boot | grep BrcmSmartPatch
 *
 * Still requires BlueToolFixup (macOS 12+ Bluetooth stack patch).
 */

#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include <IOKit/usb/IOUSBHostInterface.h>
#include <IOKit/usb/IOUSBHostPipe.h>
#include <pexpert/pexpert.h>
#include <string.h>

#include "BrcmHci.hpp"
#include <libkern/c++/OSNumber.h>
#include "Firmwares.h"

#define LOG(fmt, ...) IOLog("BrcmSmartPatch: " fmt "\n", ##__VA_ARGS__)

static const uint8_t  kEventEndpoint = 0x81;  /* BT HCI event (interrupt IN) */
static const uint32_t kMaxResets     = 3;

/* State shared by successive instances during one boot.
   sJustPatched is consumed by the very next instance (the re-enumeration we
   caused), so a later enumeration (e.g. after sleep) uploads again. */
static uint32_t sResets      = 0;
static bool     sJustPatched = false;

/* ------------------------------------------------------------------ */
/* HCI transport over IOUSBHost                                        */
/* ------------------------------------------------------------------ */

class UsbTransport final : public BrcmHci::Transport {
public:
    IOService                 *fOwner    = nullptr;
    IOUSBHostInterface        *fIntf     = nullptr;
    IOUSBHostPipe             *fPipe     = nullptr;
    IOBufferMemoryDescriptor  *fBuf      = nullptr;
    uint8_t                    fIfNum    = 0;
    bool                       fBufBusy  = false;   /* pipe still owns fBuf: never free it */

    volatile bool              fDone     = false;
    volatile IOReturn          fStatus   = kIOReturnSuccess;
    volatile uint32_t          fGot      = 0;

    static void readComplete(void *owner, void *parameter, IOReturn status, uint32_t bytes)
    {
        (void)owner;
        UsbTransport *t = static_cast<UsbTransport *>(parameter);
        t->fStatus = status;
        t->fGot    = bytes;
        t->fDone   = true;
    }

    bool sendCommand(const uint8_t *packet, uint32_t length) override
    {
        StandardUSB::DeviceRequest req;
        req.bmRequestType = 0x20;          /* host->device, class, interface */
        req.bRequest      = 0;
        req.wValue        = 0;
        req.wIndex        = fIfNum;
        req.wLength       = (uint16_t)length;
        uint32_t xfer = 0;
        IOReturn r = fIntf->deviceRequest(req, (void *)packet, xfer, 1000);
        return r == kIOReturnSuccess && xfer == length;
    }

    uint32_t readInterrupt(uint8_t *buf, uint32_t capacity, uint32_t timeoutMs) override
    {
        if (fBufBusy) return 0;
        uint32_t len = capacity < 64 ? capacity : 64;

        fDone = false; fGot = 0; fStatus = kIOReturnSuccess;
        IOUSBHostCompletion c;
        c.owner     = fOwner;
        c.action    = &UsbTransport::readComplete;
        c.parameter = this;

        if (fPipe->io(fBuf, len, &c, 0) != kIOReturnSuccess) return 0;

        for (uint32_t t = 0; t < timeoutMs && !fDone; t++) IOSleep(1);
        if (!fDone) {
            fPipe->abort();
            for (uint32_t t = 0; t < 2000 && !fDone; t++) IOSleep(1);
            if (!fDone) fBufBusy = true;
            return 0;
        }
        if (fStatus != kIOReturnSuccess || fGot == 0) return 0;
        uint32_t n = fGot > len ? len : fGot;
        memcpy(buf, fBuf->getBytesNoCopy(), n);
        return n;
    }

    void sleepMs(uint32_t ms) override { IOSleep(ms); }

    void log(const char *msg, uint32_t a, uint32_t b) override
    {
        LOG("%s (%u, %u)", msg, a, b);
    }
};

/* ------------------------------------------------------------------ */
/* Driver                                                              */
/* ------------------------------------------------------------------ */

class BrcmSmartPatch : public IOService {
    OSDeclareDefaultStructors(BrcmSmartPatch)
public:
    bool start(IOService *provider) override;
private:
    IOUSBHostInterface *findInterface(IOUSBHostDevice *dev);
    bool uploadOnce(IOUSBHostDevice *dev, const BrcmFirmware *fw);
    static const BrcmFirmware *findFirmware(IOService *provider);
};

OSDefineMetaClassAndStructors(BrcmSmartPatch, IOService)

/* Matches IOResources and stays attached, so the kext stays loaded and is
   listed by kmutil showloaded / kextstat (the USB driver above never stays
   attached: it hands the device to macOS). */
class BrcmSmartPatchResidency : public IOService {
    OSDeclareDefaultStructors(BrcmSmartPatchResidency)
public:
    bool start(IOService *provider) override
    {
        if (!IOService::start(provider)) return false;
        registerService();
        return true;
    }
};

OSDefineMetaClassAndStructors(BrcmSmartPatchResidency, IOService)

IOUSBHostInterface *BrcmSmartPatch::findInterface(IOUSBHostDevice *dev)
{
    for (int attempt = 0; attempt < 40; attempt++) {
        OSIterator *it = dev->getChildIterator(gIOServicePlane);
        if (it) {
            OSObject *o;
            while ((o = it->getNextObject())) {
                IOUSBHostInterface *intf = OSDynamicCast(IOUSBHostInterface, o);
                if (!intf) continue;
                const StandardUSB::InterfaceDescriptor *id = intf->getInterfaceDescriptor();
                if (id && id->bInterfaceNumber == 0) {
                    intf->retain();
                    it->release();
                    return intf;
                }
            }
            it->release();
        }
        IOSleep(50);
    }
    return nullptr;
}

const BrcmFirmware *BrcmSmartPatch::findFirmware(IOService *provider)
{
    OSNumber *v = OSDynamicCast(OSNumber, provider->getProperty("idVendor"));
    OSNumber *p = OSDynamicCast(OSNumber, provider->getProperty("idProduct"));
    if (!v || !p) return nullptr;
    uint16_t vid = (uint16_t)v->unsigned32BitValue();
    uint16_t pid = (uint16_t)p->unsigned32BitValue();
    for (size_t i = 0; i < sizeof(kFirmwares) / sizeof(kFirmwares[0]); i++)
        if (kFirmwares[i].vid == vid && kFirmwares[i].pid == pid) return &kFirmwares[i];
    return nullptr;
}

bool BrcmSmartPatch::uploadOnce(IOUSBHostDevice *dev, const BrcmFirmware *fw)
{
    UsbTransport t;
    t.fOwner = this;
    bool ok = false;

    t.fIntf = findInterface(dev);
    if (!t.fIntf) { LOG("interface 0 not found"); return false; }
    t.fIfNum = t.fIntf->getInterfaceDescriptor()->bInterfaceNumber;

    if (!t.fIntf->open(this)) {
        LOG("cannot open interface");
        t.fIntf->release();
        return false;
    }

    t.fPipe = t.fIntf->copyPipe(kEventEndpoint);
    t.fBuf  = IOBufferMemoryDescriptor::withCapacity(64, kIODirectionIn);

    if (t.fPipe && t.fBuf && t.fBuf->prepare() == kIOReturnSuccess) {
        BrcmHci::Uploader up(t);
        BrcmHci::Result r = up.upload(fw->data, fw->size);
        ok = (r == BrcmHci::kOk);
        if (!ok) LOG("upload failed, code %d", (int)r);
        if (!t.fBufBusy) t.fBuf->complete();
    } else {
        LOG("cannot get event pipe/buffer");
    }

    if (t.fPipe) { t.fPipe->abort(); t.fPipe->release(); }
    if (t.fBuf && !t.fBufBusy) t.fBuf->release();
    t.fIntf->close(this);
    t.fIntf->release();
    return ok;
}

bool BrcmSmartPatch::start(IOService *provider)
{
    char arg[16];
    if (PE_parse_boot_argn("-bsmoff", arg, sizeof(arg))) {
        LOG("disabled by -bsmoff");
        return false;
    }
    if (!IOService::start(provider)) return false;

    IOUSBHostDevice *dev = OSDynamicCast(IOUSBHostDevice, provider);
    if (!dev) return false;

    const BrcmFirmware *fw = findFirmware(provider);
    if (!fw) { LOG("no firmware for this device"); return false; }
    LOG("%04x:%04x %s -> %s", fw->vid, fw->pid, fw->name, fw->key);

    if (!dev->open(this)) { LOG("cannot open device"); return false; }

    const StandardUSB::ConfigurationDescriptor *cd = dev->getConfigurationDescriptor(0);
    uint8_t cfg = cd ? cd->bConfigurationValue : 1;

    if (sJustPatched) {
        /* Re-enumerated after our post-upload reset: hand the device over. */
        sJustPatched = false;
        sResets = 0;
        dev->setConfiguration(cfg, true);
        dev->close(this);
        LOG("firmware loaded, device handed over to macOS");
        return false;   /* do not stay attached */
    }

    if (dev->setConfiguration(cfg, false) != kIOReturnSuccess) {
        LOG("setConfiguration failed");
        dev->close(this);
        return false;
    }

    if (uploadOnce(dev, fw)) {
        sJustPatched = true;
        LOG("firmware upload OK, resetting port once");
        dev->reset();
        dev->close(this);
        return false;
    }

    if (sResets < kMaxResets) {
        sResets++;
        LOG("retry %u/%u: resetting USB port", sResets, kMaxResets);
        IOSleep(500);
        dev->reset();
        dev->close(this);
        return false;
    }

    LOG("giving up after %u resets", kMaxResets);
    dev->setConfiguration(cfg, true);
    dev->close(this);
    return false;
}
