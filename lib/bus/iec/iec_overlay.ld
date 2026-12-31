/* The timed IEC code of each image runs at one address, right after the interrupt
   vectors. iec_region.cpp copies the image that is needed there; iec_overlay.py
   puts the images in the flash table they are copied from. */
EXTERN(iec_image_store)
SECTIONS
{
  OVERLAY ALIGN(ABSOLUTE(.), 16) : NOCROSSREFS
  {
    .iec_img.std   { *(.iram1.iec_img_std.literal   .iram1.iec_img_std)   . = ALIGN(4); }
    .iec_img.jiffy { *(.iram1.iec_img_jiffy.literal .iram1.iec_img_jiffy) . = ALIGN(4); }
    .iec_img.host  { *(.iram1.iec_img_host.literal  .iram1.iec_img_host)  . = ALIGN(4); }
    .iec_img.fast  { *(.iram1.iec_img_fast.literal  .iram1.iec_img_fast)  . = ALIGN(4); }
  } > iram0_0_seg
  _iec_region_start = ABSOLUTE(ADDR(.iec_img.std));
  _iec_std_size     = SIZEOF(.iec_img.std);
  _iec_jiffy_size   = SIZEOF(.iec_img.jiffy);
  _iec_host_size    = SIZEOF(.iec_img.host);
  _iec_fast_size    = SIZEOF(.iec_img.fast);
} INSERT AFTER .iram0.vectors;

/* Resident code must not call or read code that may not be loaded */
NOCROSSREFS_TO(.iec_img.std   .iram0.text)
NOCROSSREFS_TO(.iec_img.jiffy .iram0.text)
NOCROSSREFS_TO(.iec_img.host  .iram0.text)
NOCROSSREFS_TO(.iec_img.fast  .iram0.text)

/* A slot is 1024 words, see iec_region_store.cpp */
ASSERT(SIZEOF(.iec_img.std)   <= 4096, "IEC image std does not fit its slot")
ASSERT(SIZEOF(.iec_img.jiffy) <= 4096, "IEC image jiffy does not fit its slot")
ASSERT(SIZEOF(.iec_img.host)  <= 4096, "IEC image host does not fit its slot")
ASSERT(SIZEOF(.iec_img.fast)  <= 4096, "IEC image fast does not fit its slot")
