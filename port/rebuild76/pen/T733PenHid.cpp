// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733Pen.h"
#include "T733TouchHidABI.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOCatalogue.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSUnserialize.h>
#include <mach/kmod.h>

extern "C" {
void t733_pen_hid_init(void) __asm__("__GLOBAL__sub_I_T733PenHid.cpp");
extern kmod_info_t g_kernel_kmod_info;
}

namespace {
// One Stylus collection. 21H461 reads tilt in single-transducer mode.
// Delivery to the application is a separate question.
constexpr uint8_t descriptor[] = {
    0x05,0x0d, 0x09,0x02, 0xa1,0x01, 0x85,T733Pen::reportId, 0x09,0x20, 0xa1,0x02,
    // Tip, barrel, eraser, invert, in range. Three bits of padding.
    0x09,0x42, 0x09,0x44, 0x09,0x45, 0x09,0x3c, 0x09,0x32,
    0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x05, 0x81,0x02,
    0x75,0x03, 0x95,0x01, 0x81,0x03,
    // Absolute X, Y followed by pressure and distance.
    0x05,0x01, 0x09,0x30, 0x09,0x31, 0x26,0xff,0x7f, 0x75,0x10, 0x95,0x02, 0x81,0x02,
    // 21H461 calibrates desktop axes to [0,1], but scales Tip Pressure
    // to [-1,1] and treats any nonzero result as touch. Give this single
    // field symmetric logical limits so actual 0..4095 maps to 0..65536
    // in 16.16. The report itself still carries the raw unsigned pressure.
    0x05,0x0d, 0x09,0x30, 0x16,0x01,0xf0, 0x26,0xff,0x0f, 0x95,0x01, 0x81,0x02,
    0x05,0x01, 0x09,0x32, 0x15,0x00, 0x26,0xff,0x00, 0x75,0x08, 0x81,0x02,
    // Signed X and Y tilt with matching physical extents in degrees.
    0x05,0x0d, 0x09,0x3d, 0x09,0x3e, 0x15,0xc1, 0x25,0x3f,
    0x35,0xc1, 0x45,0x3f, 0x65,0x14, 0x95,0x02, 0x81,0x02, 0xc0,0xc0
};
static_assert(sizeof(T733Pen::Report) == 11);

#define T733_PEN_PRODUCT "Samsung SM-T733 W9021 Pen"
bool installPersonality()
{
    static const char xml[] =
        "<array><dict>"
        "<key>IOClass</key><string>IOHIDEventDriver</string>"
        "<key>IOProviderClass</key><string>IOHIDInterface</string>"
        "<key>CFBundleIdentifier</key><string>com.apple.iokit.IOHIDFamily</string>"
        "<key>Transport</key><string>I2C</string>"
        "<key>HIDDefaultBehavior</key><string></string>"
        "<key>IOPropertyMatch</key><dict>"
        "<key>Product</key><string>" T733_PEN_PRODUCT "</string>"
        "</dict>"
        "<key>DeviceUsagePairs</key><array><dict>"
        "<key>DeviceUsagePage</key><integer>13</integer>"
        "<key>DeviceUsage</key><integer>2</integer>"
        "</dict></array>"
        "<key>PrimaryUsagePage</key><integer>13</integer>"
        "<key>PrimaryUsage</key><integer>2</integer>"
        "<key>Built-In</key><true/>"
        "<key>DisplayIntegrated</key><true/>"
        "</dict></array>";
    OSObject *root = OSUnserializeXML(xml);
    OSArray *list = OSDynamicCast(OSArray, root);
    bool ok = list && gIOCatalogue && gIOCatalogue->addDrivers(list, false);
    OSSafeReleaseNULL(root);
    return ok;
}

bool numberIs(IORegistryEntry *entry, const char *key, unsigned value)
{
    OSObject *object = entry->copyProperty(key);
    OSNumber *number = OSDynamicCast(OSNumber, object);
    const bool ok = number && number->unsigned32BitValue() == value;
    OSSafeReleaseNULL(object);
    return ok;
}

bool penUsage(IORegistryEntry *entry)
{
    return numberIs(entry, "PrimaryUsagePage", 13) && numberIs(entry, "PrimaryUsage", 2);
}

unsigned driverMatch(IORegistryEntry *entry, unsigned depth)
{
    if (entry->metaCast("IOHIDEventDriver")) {
        unsigned mask = T733Pen::EventDriver;
        if (penUsage(entry)) {
            mask |= T733Pen::DriverUsage;
        }
        OSObject *object = entry->copyProperty("Digitizer");
        OSDictionary *info = OSDynamicCast(OSDictionary, object);
        OSArray *pens = info ? OSDynamicCast(OSArray, info->getObject("Transducers")) : nullptr;
        if (pens && pens->getCount() == 1) {
            mask |= T733Pen::OneStylus;
        }
        if (info && info->getObject("collectionDispatch") == kOSBooleanFalse) {
            mask |= T733Pen::SingleDispatch;
        }
        OSSafeReleaseNULL(object);
        return mask;
    }
    if (!depth) {
        return 0;
    }
    OSIterator *children = entry->getChildIterator(gIOServicePlane);
    unsigned mask = 0;
    if (children) {
        while (OSObject *node = children->getNextObject()) {
            IORegistryEntry *child = OSDynamicCast(IORegistryEntry, node);
            // Never combine partial matches from different services.
            if (child && (mask = driverMatch(child, depth - 1))) {
                break;
            }
        }
        children->release();
    }
    return mask;
}
} // namespace

class T733PenHid : public IOHIDDevice {
    OSDeclareDefaultStructors(T733PenHid)
    IOWorkLoop *loop = nullptr;

    static IOReturn send(OSObject *owner, void *input, void *, void *, void *)
    {
        auto *device = OSDynamicCast(T733PenHid, owner);
        if (!device || !input) {
            return kIOReturnBadArgument;
        }
        IOBufferMemoryDescriptor *buffer =
            IOBufferMemoryDescriptor::withBytes(input, sizeof(T733Pen::Report), kIODirectionNone);
        if (!buffer) {
            return kIOReturnNoMemory;
        }
        IOReturn result = device->handleReport(buffer, 0, 0);
        buffer->release();
        return result;
    }

public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("I2C"); }
    OSString *newProductString() const override { return OSString::withCString(T733_PEN_PRODUCT); }

    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        if (!out) {
            return kIOReturnBadArgument;
        }
        *out = IOBufferMemoryDescriptor::withBytes(descriptor, sizeof(descriptor), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }

    bool start(IOService *provider) override
    {
        loop = IOWorkLoop::workLoop();
        if (!loop) {
            return false;
        }
        setProperty("Built-In", true);
        setProperty("HIDDefaultBehavior", true);
        setProperty("DisplayIntegrated", true);
        if (!IOHIDDevice::start(provider)) {
            return false;
        }
        registerService();
        return true;
    }

    void free() override
    {
        OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }

    IOReturn report(const T733Pen::Report &sample)
    {
        return loop->runAction(send, this, const_cast<T733Pen::Report *>(&sample));
    }
};

OSDefineMetaClassAndStructors(T733PenHid, IOHIDDevice)

namespace T733Pen {
static T733PenHid *pen;

HidStage startHid()
{
    // The touch worker has already loaded the original IOHIDFamily. Do
    // not replace its service or install a dispatch hook for the pen.
    const OSSymbol *name = OSSymbol::withCString("IOHIDDevice");
    const OSMetaClass *meta = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    const bool compatible = meta && meta->getClassSize() == sizeof(IOHIDDevice);
    OSSafeReleaseNULL(name);
    if (!compatible) {
        return HidStage::Abi;
    }
    if (!installPersonality()) {
        return HidStage::Personality;
    }
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        return HidStage::PreLoad;
    }
    t733_pen_hid_init();
    if (OSMetaClass::postModLoad(handle) != kOSReturnSuccess) {
        return HidStage::PostLoad;
    }
    OSDictionary *match = IOService::serviceMatching("IOHIDResource");
    IOService *parent = match ? IOService::waitForMatchingService(match, 5000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (!parent) {
        return HidStage::Parent;
    }
    T733PenHid *device = new T733PenHid;
    HidStage result = HidStage::Ready;
    if (!device) {
        result = HidStage::Allocate;
    } else if (!device->init()) {
        result = HidStage::Init;
    } else if (!device->attach(parent)) {
        result = HidStage::Attach;
    } else if (!device->start(parent)) {
        device->detach(parent);
        result = HidStage::Start;
    } else {
        pen = device;
    }
    if (!pen) {
        OSSafeReleaseNULL(device);
    }
    parent->release();
    return result;
}

unsigned binding()
{
    if (!pen) {
        return 0;
    }
    unsigned mask = driverMatch(pen, 4);
    if (penUsage(pen)) {
        mask |= PenUsage;
    }
    if (numberIs(pen, "MaxInputReportSize", sizeof(Report))) {
        mask |= InputLength;
    }
    OSObject *object = pen->copyProperty("Product");
    OSString *product = OSDynamicCast(OSString, object);
    if (product && product->isEqualTo(T733_PEN_PRODUCT)) {
        mask |= Product;
    }
    OSSafeReleaseNULL(object);
    object = pen->copyProperty("ReportDescriptor");
    OSData *bytes = OSDynamicCast(OSData, object);
    if (bytes && bytes->getLength() == sizeof(descriptor) && bytes->isEqualTo(descriptor, sizeof(descriptor))) {
        mask |= Descriptor;
    }
    OSSafeReleaseNULL(object);
    return mask;
}

uint32_t publish(const Report &report)
{
    return static_cast<uint32_t>(pen ? pen->report(report) : kIOReturnNotReady);
}
} // namespace T733Pen
