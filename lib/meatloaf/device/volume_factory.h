#ifndef MEATLOAF_VOLUME_FACTORY_H
#define MEATLOAF_VOLUME_FACTORY_H

#include <string>
class MFile;

using VolumeFactory = MFile* (*)(const std::string& path);

void set_sd_volume_factory(VolumeFactory factory);
void set_usb_volume_factory(VolumeFactory factory);
VolumeFactory sd_volume_factory();
VolumeFactory usb_volume_factory();

#endif