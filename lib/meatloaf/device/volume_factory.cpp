#include "volume_factory.h"

static VolumeFactory g_sd = nullptr;
static VolumeFactory g_usb = nullptr;

void set_sd_volume_factory(VolumeFactory factory) { g_sd = factory; }
void set_usb_volume_factory(VolumeFactory factory) { g_usb = factory; }
VolumeFactory sd_volume_factory() { return g_sd; }
VolumeFactory usb_volume_factory() { return g_usb; }