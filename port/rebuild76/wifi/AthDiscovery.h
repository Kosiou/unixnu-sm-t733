#pragma once
// Installed in bsd/dev only when the board also links libWifiCore.
// The two users already include IOKit and its io_object_t definition.
extern "C" bool t733_wlan_registry_compat(io_object_t object,const char *name);
