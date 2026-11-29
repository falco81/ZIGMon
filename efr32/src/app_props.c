/* ZIGMon radio - the Gecko bootloader's application properties. The startup file puts a pointer to
 * this struct in word 13 of the vector table (SL_APP_PROPERTIES), where the bootloader and
 * tools/gbl.py look for it. Unsigned: signatureType NONE (efr32/README.md, "Unsigned images").
 *
 * The version is deliberately low (1.0.0 = 0x00010000): a bootloader with rollback protection
 * refuses an application older than the newest it has run, so a low version can never lock out
 * the Zigbee firmware that comes back later (ours would be refused instead, which is safe). */
#include "api/application_properties.h"

#include "zr_app.h"

const ApplicationProperties_t sl_app_properties = {
    .magic = APPLICATION_PROPERTIES_MAGIC,
    .structVersion = APPLICATION_PROPERTIES_VERSION,
    .signatureType = APPLICATION_SIGNATURE_NONE,
    .signatureLocation = 0,
    .app =
        {
            .type = APPLICATION_TYPE_FLEX,
            .version = ((uint32_t)ZR_VER_MAJOR << 16) | ((uint32_t)ZR_VER_MINOR << 8) | ZR_VER_PATCH,
            .capabilities = 0,
            .productId = {'Z', 'I', 'G', 'M', 'o', 'n', ' ', 'r', 'a', 'd', 'i', 'o', 0, 0, 0, 0},
        },
    .cert = 0,
    .longTokenSectionAddress = 0,
    .decryptKey = {0},
};
