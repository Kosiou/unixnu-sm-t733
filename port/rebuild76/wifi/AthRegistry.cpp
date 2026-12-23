// 76b prelinks IONetworkingFamily. Never register replacement classes
// under Apple's class names. Make the scanned radio discoverable before
// BSD announces en0, then match the same interface again after attachment.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSString.h>
#include <sys/errno.h>
#include "AthApple.h"
#include "AthRegistry.h"
#include "AthDiscovery.h"
#include "AthController.h"

class T733WlanController final: public IOServiceCompatibility {
    OSDeclareDefaultStructors(T733WlanController);
};
class T733WlanInterface final: public IOServiceCompatibility {
    OSDeclareDefaultStructors(T733WlanInterface);
public:
    using IOServiceCompatibility::copyProperty;
    OSObject *copyProperty(const char *key) const override;
};
OSDefineMetaClassAndStructors(T733WlanController,IOServiceCompatibility);
OSDefineMetaClassAndStructors(T733WlanInterface,IOServiceCompatibility);

namespace {
constexpr char networkClass[]="IONetworkInterface";
constexpr char wirelessClass[]="IO80211Controller";
struct t733_registry_stats stats;
unsigned publication_started;
// IOService::matchInternal compares the class and any IOPropertyMatch
// keys against this dictionary for a user compatibility query. Build it
// once, before the service is published. No replacement C++ network class.
bool describe(IOServiceCompatibility *service,const char *name){
    auto *props=service->dictionaryWithProperties();
    auto *type=OSString::withCString(name);
    bool ok=props && type && props->setObject("IOClass",type) &&
            service->setProperty("IOCompatibilityProperties",props);
    OSSafeReleaseNULL(type);
    OSSafeReleaseNULL(props);
    return ok;
}
// Only the lifecycle worker can start and remove these two services.
T733WlanController *controller;
T733WlanInterface *interface;
IOService *wlan(const unsigned char *mac,unsigned char *out=nullptr){
    if(!mac && !out)return nullptr;
    auto *entry=IORegistryEntry::fromPath("/arm-io/wlan",gIODTPlane);
    if(!entry)return nullptr;
    auto *nub=OSDynamicCast(IOService,entry);
    auto *compatible=OSDynamicCast(OSData,entry->getProperty("compatible"));
    auto *address=OSDynamicCast(OSData,entry->getProperty("local-mac-address"));
    static const char chip[]="qcom,wcn6750";
    if(!nub || !nub->inPlane(gIOServicePlane) || !compatible || compatible->getLength()!=sizeof(chip) ||
       memcmp(compatible->getBytesNoCopy(),chip,sizeof(chip)) ||
       !address || address->getLength()!=6){
        entry->release();
        return nullptr;
    }
    unsigned char value[6];
    memcpy(value,address->getBytesNoCopy(),sizeof(value));
    if((value[0]&1) || !(value[0]|value[1]|value[2]|value[3]|value[4]|value[5]) ||
       (mac && memcmp(value,mac,6))){
        entry->release();
        return nullptr;
    }
    if(out)memcpy(out,value,sizeof(value));
    return nub; // transfer the fromPath reference
}
bool start(IOService *service,IOService *parent){
    if(!service->attach(parent))return false;
    if(service->start(parent))return true;
    service->detach(parent);
    return false;
}
bool match(IOService *service){
    constexpr IOOptionBits ready=kIOServiceRegisteredState|kIOServiceMatchedState;
    service->registerService(kIOServiceSynchronous);
    return (service->getState() & (ready|kIOServiceInactiveState))==ready;
}
int matchRadio(){
    auto *stackMatch=IOService::serviceMatching("IONetworkStack");
    auto *stack=stackMatch?IOService::copyMatchingService(stackMatch):nullptr;
    __atomic_store_n(&stats.stack,stack?1u:0u,__ATOMIC_RELAXED);
    OSSafeReleaseNULL(stack);
    OSSafeReleaseNULL(stackMatch);
    if(t733_driver_ending())return ECANCELED;
    if(!match(controller))return ENXIO;
    if(t733_driver_ending())return ECANCELED;
    __atomic_store_n(&publication_started,1u,__ATOMIC_RELEASE);
    return match(interface)?0:ENXIO;
}
}
// IOCopyPropertyCompatible uses the C-string overload for single-property
// reads. Leave the retained object untouched. No property data or caller
// identifiers are copied into diagnostics.
OSObject *T733WlanInterface::copyProperty(const char *key) const {
    auto *value=IOServiceCompatibility::copyProperty(key);
    if(value && key && !strcmp(key,"IO80211InterfaceRole") && !t733_driver_ending()){
        const auto caller=t733_apple_client();
        if(caller==T733_WIFI_CONFIG)__atomic_fetch_add(&stats.config_roles,1u,__ATOMIC_RELAXED);
        if(caller==T733_WIFI_MANAGER)__atomic_fetch_add(&stats.manager_roles,1u,__ATOMIC_RELAXED);
    }
    return value;
}
// The XNU hook is used only for userspace matching and IOObjectConformsTo.
// configd can install its first-match notification before the radio starts.
// Check the retained object itself, never the worker's unretained globals.
extern "C" bool t733_wlan_registry_compat(io_object_t object,const char *name){
    if(!name || t733_driver_ending())return false;
    unsigned *counter=nullptr;
    if(!strcmp(name,networkClass)){
        if(!object)counter=&stats.queries;
        else if(OSDynamicCast(T733WlanInterface,object))counter=&stats.interfaces;
    }else if(object && !strcmp(name,wirelessClass) && OSDynamicCast(T733WlanController,object)){
        counter=&stats.controllers;
    }
    if(!counter)return false;
    auto caller=t733_apple_client();
    if(caller==T733_WIFI_NONE)return false;
    if(caller==T733_WIFI_MANAGER)counter=&stats.manager;
    __atomic_fetch_add(counter,1u,__ATOMIC_RELAXED);
    return true;
}
struct t733_registry_stats t733_registry_status(void){
#define FIELD(f) __atomic_load_n(&stats.f,__ATOMIC_RELAXED)
    return {FIELD(stack),FIELD(queries),FIELD(interfaces),FIELD(controllers),FIELD(manager),
            FIELD(config_roles),FIELD(manager_roles)};
#undef FIELD
}
int t733_registry_address(unsigned char *out){
    if(!out)return EINVAL;
    auto *node=wlan(nullptr,out);
    if(!node)return ENXIO;
    node->release();
    return 0;
}
int t733_registry_identity(const unsigned char *mac){
    auto *node=wlan(mac);
    if(!node)return ENXIO;
    node->release();
    return 0;
}
int t733_registry_start(const unsigned char *mac){
    if(!mac || mac[0]&1 || !(mac[0]|mac[1]|mac[2]|mac[3]|mac[4]|mac[5]))return EINVAL;
    if(controller || interface)return EBUSY;
    auto *platform=wlan(mac);
    if(!platform)return ENXIO;
    auto *root=OSTypeAlloc(T733WlanController);
    auto *net=OSTypeAlloc(T733WlanInterface);
    auto *address=OSData::withBytes(mac,6);
    int error=ENOMEM;
    if(!root || !net || !address || !root->init() || !net->init())goto failed;
    root->setName("T733WlanController");
    net->setName("T733WlanInterface");
    if(!root->setProperty("IOMACAddress",address) || !root->setProperty("IOBuiltin",true) ||
       !root->setProperty("SelfNamed",true) ||
       !net->setProperty("BSD Name","en0") || !net->setProperty("IOInterfaceName","en0") ||
       !net->setProperty("IOInterfaceNamePrefix","en") ||
       !net->setProperty("IOInterfaceType",6ULL,32) || !net->setProperty("IOInterfaceUnit",0ULL,32) ||
       !net->setProperty("IOBuiltin",true) || !net->setProperty("IOPrimaryInterface",true) ||
       !net->setProperty("IO80211InterfaceRole","Infrastructure") ||
       !describe(root,wirelessClass) || !describe(net,networkClass))goto failed;
    error=ENXIO;
    if(!start(root,platform))goto failed;
    if(!start(net,root)){
        root->stop(platform);
        root->detach(platform);
        goto failed;
    }
    platform->release();
    address->release();
    controller=root;interface=net;
    // The lifecycle worker owns both services even if matching fails.
    // Its common stop path terminates the child before the controller.
    return matchRadio();
failed:
    platform->release();
    OSSafeReleaseNULL(address);
    OSSafeReleaseNULL(net);
    OSSafeReleaseNULL(root);
    return error;
}
unsigned t733_registry_publication_started(void){
    return __atomic_load_n(&publication_started,__ATOMIC_ACQUIRE);
}
void t733_registry_publish(void){
    // wifid's first Matched callback can run before the media ioctl
    // exists. Re-match after ifnet_attach, as IONetworkStack does.
    // Do not create a second object or replay FirstMatch.
    if(!t733_driver_ending())interface->registerService(kIOServiceAsynchronous);
}
int t733_registry_stop(void){
    if(interface){
        if(!interface->terminate(kIOServiceSynchronous))return EBUSY;
        OSSafeReleaseNULL(interface);
    }
    if(controller){
        if(!controller->terminate(kIOServiceSynchronous))return EBUSY;
        OSSafeReleaseNULL(controller);
    }
    return 0;
}
#pragma clang diagnostic pop
