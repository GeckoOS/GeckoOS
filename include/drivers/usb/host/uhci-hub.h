#pragma once

#include <sys/types.h>
#include <drivers/usb/host/uhci-hcd.h>

enum UHCI_Port_Commands {
    HubDescriptors,
    ClearHubFeature,
    ClearPortFeature,
    GetBusState,
    GetHubDescriptor,
    GetHubStatus,
    GetPortStatus,
    SetHubDescriptor,
    SetHubFeature,
    SetPortFeature
};

int uhci_hub_control(struct uhci_hcd* uhci, u16 typerq, u16 wvalue, u16 windex, char* buf, u16 wlength);