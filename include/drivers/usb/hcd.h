#pragma once

#include "drivers/pci.h"

struct hcd {
    struct pci_dev* controller_hcd;

};