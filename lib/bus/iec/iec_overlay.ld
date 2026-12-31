/* The timed IEC code of each image runs at one address, right after the interrupt
   vectors. iec_region.cpp copies the image that is needed there; iec_overlay.py
   puts the images in the flash table they are copied from. */
EXTERN(iec_image_store)
SECTIONS
{
  OVERLAY ALIGN(ABSOLUTE(.), 16) : NOCROSSREFS
  {
    .iec_img.std       { *(.iram1.iec_img_std.literal       .iram1.iec_img_std)       . = ALIGN(4); }
    .iec_img.jiffy     { *(.iram1.iec_img_jiffy.literal     .iram1.iec_img_jiffy)     . = ALIGN(4); }
    .iec_img.host      { *(.iram1.iec_img_host.literal      .iram1.iec_img_host)      . = ALIGN(4); }
    .iec_img.fast      { *(.iram1.iec_img_fast.literal      .iram1.iec_img_fast)      . = ALIGN(4); }
    .iec_img.fastdev   { *(.iram1.iec_img_fastdev.literal   .iram1.iec_img_fastdev)   . = ALIGN(4); }
    .iec_img.dolphin   { *(.iram1.iec_img_dolphin.literal   .iram1.iec_img_dolphin)   . = ALIGN(4); }
    .iec_img.epyx      { *(.iram1.iec_img_epyx.literal      .iram1.iec_img_epyx)      . = ALIGN(4); }
    .iec_img.fc3       { *(.iram1.iec_img_fc3.literal       .iram1.iec_img_fc3)       . = ALIGN(4); }
    .iec_img.fc3old    { *(.iram1.iec_img_fc3old.literal    .iram1.iec_img_fc3old)    . = ALIGN(4); }
    .iec_img.ar6       { *(.iram1.iec_img_ar6.literal       .iram1.iec_img_ar6)       . = ALIGN(4); }
    .iec_img.hypraload { *(.iram1.iec_img_hypraload.literal .iram1.iec_img_hypraload) . = ALIGN(4); }
    .iec_img.turbodisk { *(.iram1.iec_img_turbodisk.literal .iram1.iec_img_turbodisk) . = ALIGN(4); }
    .iec_img.geos      { *(.iram1.iec_img_geos.literal      .iram1.iec_img_geos)      . = ALIGN(4); }
    .iec_img.uload3    { *(.iram1.iec_img_uload3.literal    .iram1.iec_img_uload3)    . = ALIGN(4); }
    .iec_img.clocked   { *(.iram1.iec_img_clocked.literal   .iram1.iec_img_clocked)   . = ALIGN(4); }
    .iec_img.n0sd0s    { *(.iram1.iec_img_n0sd0s.literal    .iram1.iec_img_n0sd0s)    . = ALIGN(4); }
    .iec_img.dreamload { *(.iram1.iec_img_dreamload.literal .iram1.iec_img_dreamload) . = ALIGN(4); }
    .iec_img.gijoe     { *(.iram1.iec_img_gijoe.literal     .iram1.iec_img_gijoe)     . = ALIGN(4); }
    .iec_img.nippon    { *(.iram1.iec_img_nippon.literal    .iram1.iec_img_nippon)    . = ALIGN(4); }
    .iec_img.mmzak     { *(.iram1.iec_img_mmzak.literal     .iram1.iec_img_mmzak)     . = ALIGN(4); }
    .iec_img.nostalgia { *(.iram1.iec_img_nostalgia.literal .iram1.iec_img_nostalgia) . = ALIGN(4); }
    .iec_img.neciffl   { *(.iram1.iec_img_neciffl.literal   .iram1.iec_img_neciffl)   . = ALIGN(4); }
    .iec_img.bksload   { *(.iram1.iec_img_bksload.literal   .iram1.iec_img_bksload)   . = ALIGN(4); }
    .iec_img.sams      { *(.iram1.iec_img_sams.literal      .iram1.iec_img_sams)      . = ALIGN(4); }
    .iec_img.transwarp { *(.iram1.iec_img_transwarp.literal .iram1.iec_img_transwarp) . = ALIGN(4); }
    .iec_img.ultraboot { *(.iram1.iec_img_ultraboot.literal .iram1.iec_img_ultraboot) . = ALIGN(4); }
    /* The linker makes room for the largest image only if the last section is not
       empty, and a build without EXTRA_FASTLOADERS has no code for the last images. */
    .iec_region_end    { . += 4; }
  } > iram0_0_seg
  _iec_region_start = ABSOLUTE(ADDR(.iec_img.std));
} INSERT AFTER .iram0.vectors;

/* Resident code must not call or read code that may not be loaded */
NOCROSSREFS_TO(.iec_img.std       .iram0.text)
NOCROSSREFS_TO(.iec_img.jiffy     .iram0.text)
NOCROSSREFS_TO(.iec_img.host      .iram0.text)
NOCROSSREFS_TO(.iec_img.fast      .iram0.text)
NOCROSSREFS_TO(.iec_img.fastdev   .iram0.text)
NOCROSSREFS_TO(.iec_img.dolphin   .iram0.text)
NOCROSSREFS_TO(.iec_img.epyx      .iram0.text)
NOCROSSREFS_TO(.iec_img.fc3       .iram0.text)
NOCROSSREFS_TO(.iec_img.fc3old    .iram0.text)
NOCROSSREFS_TO(.iec_img.ar6       .iram0.text)
NOCROSSREFS_TO(.iec_img.hypraload .iram0.text)
NOCROSSREFS_TO(.iec_img.turbodisk .iram0.text)
NOCROSSREFS_TO(.iec_img.geos      .iram0.text)
NOCROSSREFS_TO(.iec_img.uload3    .iram0.text)
NOCROSSREFS_TO(.iec_img.clocked   .iram0.text)
NOCROSSREFS_TO(.iec_img.n0sd0s    .iram0.text)
NOCROSSREFS_TO(.iec_img.dreamload .iram0.text)
NOCROSSREFS_TO(.iec_img.gijoe     .iram0.text)
NOCROSSREFS_TO(.iec_img.nippon    .iram0.text)
NOCROSSREFS_TO(.iec_img.mmzak     .iram0.text)
NOCROSSREFS_TO(.iec_img.nostalgia .iram0.text)
NOCROSSREFS_TO(.iec_img.neciffl   .iram0.text)
NOCROSSREFS_TO(.iec_img.bksload   .iram0.text)
NOCROSSREFS_TO(.iec_img.sams      .iram0.text)
NOCROSSREFS_TO(.iec_img.transwarp .iram0.text)
NOCROSSREFS_TO(.iec_img.ultraboot .iram0.text)

/* The most that an image may take: IEC_IMAGE_MAX_WORDS in iec_image.h */
ASSERT(SIZEOF(.iec_img.std      ) <= 4096, "IEC image std is too big")
ASSERT(SIZEOF(.iec_img.jiffy    ) <= 4096, "IEC image jiffy is too big")
ASSERT(SIZEOF(.iec_img.host     ) <= 4096, "IEC image host is too big")
ASSERT(SIZEOF(.iec_img.fast     ) <= 4096, "IEC image fast is too big")
ASSERT(SIZEOF(.iec_img.fastdev  ) <= 4096, "IEC image fastdev is too big")
ASSERT(SIZEOF(.iec_img.dolphin  ) <= 4096, "IEC image dolphin is too big")
ASSERT(SIZEOF(.iec_img.epyx     ) <= 4096, "IEC image epyx is too big")
ASSERT(SIZEOF(.iec_img.fc3      ) <= 4096, "IEC image fc3 is too big")
ASSERT(SIZEOF(.iec_img.fc3old   ) <= 4096, "IEC image fc3old is too big")
ASSERT(SIZEOF(.iec_img.ar6      ) <= 4096, "IEC image ar6 is too big")
ASSERT(SIZEOF(.iec_img.hypraload) <= 4096, "IEC image hypraload is too big")
ASSERT(SIZEOF(.iec_img.turbodisk) <= 4096, "IEC image turbodisk is too big")
ASSERT(SIZEOF(.iec_img.geos     ) <= 4096, "IEC image geos is too big")
ASSERT(SIZEOF(.iec_img.uload3   ) <= 4096, "IEC image uload3 is too big")
ASSERT(SIZEOF(.iec_img.clocked  ) <= 4096, "IEC image clocked is too big")
ASSERT(SIZEOF(.iec_img.n0sd0s   ) <= 4096, "IEC image n0sd0s is too big")
ASSERT(SIZEOF(.iec_img.dreamload) <= 4096, "IEC image dreamload is too big")
ASSERT(SIZEOF(.iec_img.gijoe    ) <= 4096, "IEC image gijoe is too big")
ASSERT(SIZEOF(.iec_img.nippon   ) <= 4096, "IEC image nippon is too big")
ASSERT(SIZEOF(.iec_img.mmzak    ) <= 4096, "IEC image mmzak is too big")
ASSERT(SIZEOF(.iec_img.nostalgia) <= 4096, "IEC image nostalgia is too big")
ASSERT(SIZEOF(.iec_img.neciffl  ) <= 4096, "IEC image neciffl is too big")
ASSERT(SIZEOF(.iec_img.bksload  ) <= 4096, "IEC image bksload is too big")
ASSERT(SIZEOF(.iec_img.sams     ) <= 4096, "IEC image sams is too big")
ASSERT(SIZEOF(.iec_img.transwarp) <= 4096, "IEC image transwarp is too big")
ASSERT(SIZEOF(.iec_img.ultraboot) <= 4096, "IEC image ultraboot is too big")
