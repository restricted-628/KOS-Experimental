/* KallistiOS ##version##

   dc/gdrom_spi.h
   Copyright (C) 2026 Joseph Black
*/

#ifndef __DC_GDROM_SPI_H
#define __DC_GDROM_SPI_H

#include <stdint.h>

/** \brief Address encoding for both points in an SPI read. */
typedef enum gdrom_spi_point_type {
    GDROM_SPI_POINT_FAD = 1,
    GDROM_SPI_POINT_MSF = 2
} gdrom_spi_point_type_t;

/** \brief Sector format to require from the drive. */
typedef enum gdrom_spi_expected_type {
    GDROM_SPI_EXPECT_ANY          = 0,
    GDROM_SPI_EXPECT_CDDA         = 1,
    GDROM_SPI_EXPECT_MODE1        = 2,
    GDROM_SPI_EXPECT_MODE2        = 3,
    GDROM_SPI_EXPECT_MODE2_FORM1  = 4,
    GDROM_SPI_EXPECT_MODE2_FORM2  = 5,
    GDROM_SPI_EXPECT_MODE2_NON_XA = 6
} gdrom_spi_expected_type_t;

/** \brief Combine adjacent fields, or select OTHER for all 2352 bytes. */
typedef enum gdrom_spi_data_select {
    GDROM_SPI_SELECT_OTHER     = 0x1,
    GDROM_SPI_SELECT_DATA      = 0x2,
    GDROM_SPI_SELECT_SUBHEADER = 0x4,
    GDROM_SPI_SELECT_HEADER    = 0x8
} gdrom_spi_data_select_t;

/** \brief Parameters for one direct CD_READ or CD_READ2 command.

    MSF uses binary minutes, seconds and frames packed as 0xMMSSFF.
    Both addresses use the same encoding. Zero next selects CD_READ.
*/
typedef struct gdrom_spi_read_params {
    gdrom_spi_point_type_t type;        /**< \brief FAD or MSF. */
    gdrom_spi_expected_type_t expected; /**< \brief Expected data type. */
    uint8_t data_select;                /**< \brief Sector field mask. */
    uint32_t start;                     /**< \brief First sector. */
    uint32_t sectors;                   /**< \brief 24 bits, or 16 with next. */
    uint32_t next;                      /**< \brief Optional pre-read point. */
} gdrom_spi_read_params_t;

/** \brief Read-only SPI response pages. Values are packet opcodes. */
typedef enum gdrom_spi_page {
    GDROM_SPI_PAGE_STATUS = 0x10,
    GDROM_SPI_PAGE_MODE = 0x11,
    GDROM_SPI_PAGE_ERROR = 0x13,
    GDROM_SPI_PAGE_TOC = 0x14,
    GDROM_SPI_PAGE_SESSION = 0x15,
    GDROM_SPI_PAGE_SUBCODE = 0x40
} gdrom_spi_page_t;

/** \brief Drive interface modes, independent of disc rotation speed. */
typedef enum gdrom_spi_transfer_mode {
    GDROM_SPI_PIO_DEFAULT = 0,
    GDROM_SPI_PIO_DEFAULT_ALT = 1,
    GDROM_SPI_PIO0 = 8, GDROM_SPI_PIO1, GDROM_SPI_PIO2,
    GDROM_SPI_PIO3, GDROM_SPI_PIO4,
    GDROM_SPI_MWDMA0 = 0x20, GDROM_SPI_MWDMA1, GDROM_SPI_MWDMA2
} gdrom_spi_transfer_mode_t;

/** \brief Decoded A1h response. Text preserves spaces and adds a terminator. */
typedef struct gdrom_spi_identity {
    uint8_t manufacturer_id, model_id, version_id;
    char manufacturer[17], model[17], firmware[17];
} gdrom_spi_identity_t;

/** \brief Full diagnostic result from the Error register after 90h. */
typedef enum gdrom_spi_diagnostic {
    GDROM_SPI_DIAG_OK = 1,
    GDROM_SPI_DIAG_BUFFER = 3,
    GDROM_SPI_DIAG_ODC = 4,
    GDROM_SPI_DIAG_CPU = 5,
    GDROM_SPI_DIAG_DSC = 6,
    GDROM_SPI_DIAG_OTHER = 7
} gdrom_spi_diagnostic_t;

/** \brief Appendix I, packed as (ASC << 8) | ASCQ.

    The sense key remains significant, including for 0000h. Optional and
    unrecognized codes remain available in the original sense fields.
*/
typedef enum gdrom_spi_additional_sense {
    GDROM_SPI_ASC_NONE = 0x0000,
    GDROM_SPI_ASC_PLAY_STOPPED = 0x0014,
    GDROM_SPI_ASC_TRACK_NOT_FOUND = 0x0200,
    GDROM_SPI_ASC_BECOMING_READY = 0x0401,
    GDROM_SPI_ASC_TRACK_JUMP = 0x0900,
    GDROM_SPI_ASC_FOCUS = 0x0902,
    GDROM_SPI_ASC_SPINDLE = 0x0903,
    GDROM_SPI_ASC_LASER = 0x0904,
    GDROM_SPI_ASC_SERVO = 0x0990,
    GDROM_SPI_ASC_UNRECOVERABLE = 0x1100,
    GDROM_SPI_ASC_SEEK = 0x1500,
    GDROM_SPI_ASC_ADDRESS_RECOVERED = 0x1705,
    GDROM_SPI_ASC_CORRECTED = 0x1800,
    GDROM_SPI_ASC_RETRIED = 0x1801,
    GDROM_SPI_ASC_BAD_COMMAND = 0x2000,
    GDROM_SPI_ASC_BAD_ADDRESS = 0x2100,
    GDROM_SPI_ASC_BAD_FIELD = 0x2400,
    GDROM_SPI_ASC_BAD_PARAMETER = 0x2600,
    GDROM_SPI_ASC_MEDIA_CHANGED = 0x2800,
    GDROM_SPI_ASC_RESET = 0x2900,
    GDROM_SPI_ASC_MEDIA_UNSUPPORTED = 0x2c01,
    GDROM_SPI_ASC_NO_MEDIA = 0x3a00,
    GDROM_SPI_ASC_INTERNAL = 0x4400,
    GDROM_SPI_ASC_OVERLAPPED_COMMAND = 0x4e00,
    GDROM_SPI_ASC_LOAD_EJECT = 0x5300,
    GDROM_SPI_ASC_TOC = 0x5700,
    GDROM_SPI_ASC_PLAY_BOUNDARY = 0x6300,
    GDROM_SPI_ASC_WRONG_MODE = 0x6400,
    GDROM_SPI_ASC_CONTAMINATION = 0x9200,
    GDROM_SPI_ASC_AUDIO_ERROR = 0xb900
} gdrom_spi_additional_sense_t;

/** \brief Media catalog or current track recording code from GET_SCD. */
typedef struct gdrom_spi_code {
    uint8_t audio_status;
    uint8_t frame;
    uint8_t valid;
    char text[14]; /**< \brief 13 catalog digits or 12 ISRC characters plus NUL. */
} gdrom_spi_code_t;

#endif /* __DC_GDROM_SPI_H */
