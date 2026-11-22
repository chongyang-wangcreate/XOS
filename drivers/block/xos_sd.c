#include "types.h"
#include "string.h"
#include "error.h"
#include "spinlock.h"
#include "xos_block_dev.h"
#include "xos_partition.h"
#include "xos_sd.h"

#define MMC_GO_IDLE_STATE       0U
#define MMC_ALL_SEND_CID        2U
#define SD_SEND_RELATIVE_ADDR   3U
#define MMC_SELECT_CARD         7U
#define SD_SEND_IF_COND         8U
#define MMC_SEND_CSD            9U
#define MMC_SEND_STATUS         13U
#define MMC_READ_SINGLE_BLOCK   17U
#define MMC_WRITE_BLOCK         24U
#define SD_APP_OP_COND          41U
#define MMC_APP_CMD             55U

#define MMC_OCR_BUSY            (1U << 31)
#define MMC_OCR_SECTOR_MODE     (1U << 30)
#define MMC_OCR_VOLTAGES        0x00ff8000U
#define MMC_R1_ERRORS          0xfdffa088U
#define MMC_R1_READY           (1U << 8)
#define MMC_R1_STATE_MASK      (15U << 9)
#define MMC_R1_STATE_TRANSFER  (4U << 9)
#define SD_R6_ERRORS           0xe000U
#define SD_APP_CMD_ACCEPTED     (1U << 5)
#define MMC_INIT_POLLS         1000U
#define MMC_READY_POLLS        1000U

static int sd_command(xos_sd_card_t *card, xos_sd_command_t *cmd)
{
    int ret = card->host->ops->request(card->host, cmd);

    if (ret < 0) {
        return ret;
    }
    if ((cmd->response_type == XOS_SD_RSP_R1 ||
         cmd->response_type == XOS_SD_RSP_R1B) &&
        (cmd->response[0] & MMC_R1_ERRORS)) {
        return -EIO;
    }
    if (cmd->response_type == XOS_SD_RSP_R6 &&
        (cmd->response[0] & SD_R6_ERRORS)) {
        return -EIO;
    }
    return 0;
}

static int sd_simple_command(xos_sd_card_t *card, uint32 opcode,
                             uint32 argument, enum xos_sd_response type,
                             uint32 *response)
{
    xos_sd_command_t cmd = {0};
    int ret;

    cmd.opcode = opcode;
    cmd.argument = argument;
    cmd.response_type = type;
    ret = sd_command(card, &cmd);
    if (ret == 0 && response != NULL) {
        *response = cmd.response[0];
    }
    return ret;
}

static int sd_wait_ready(xos_sd_card_t *card)
{
    uint32 status;
    uint32 i;
    int ret;

    for (i = 0; i < MMC_READY_POLLS; i++) {
        ret = sd_simple_command(card, MMC_SEND_STATUS,
                                  (uint32)card->rca << 16,
                                  XOS_SD_RSP_R1, &status);
        if (ret < 0) {
            return ret;
        }
        if ((status & MMC_R1_READY) != 0 &&
            (status & MMC_R1_STATE_MASK) == MMC_R1_STATE_TRANSFER) {
            return 0;
        }
        card->host->ops->delay_us(card->host, 1000U);
    }
    return -EIO;
}

static int sd_identify(xos_sd_card_t *card)
{
    xos_sd_command_t cmd = {0};
    uint32 ocr;
    uint32 response;
    uint32 i;
    int ret;

    if (card->host->ops->set_clock != NULL) {
        ret = card->host->ops->set_clock(card->host, 400000U);
        if (ret < 0) {
            return ret;
        }
    }
    ret = sd_simple_command(card, MMC_GO_IDLE_STATE, 0,
                              XOS_SD_RSP_NONE, NULL);
    if (ret < 0) {
        return ret;
    }
    ret = sd_simple_command(card, SD_SEND_IF_COND, 0x1aaU,
                            XOS_SD_RSP_R7, &response);
    if (ret < 0) {
        return ret;
    }
    if (response != 0x1aaU) {
        return -EOPNOTSUPP;
    }
    for (i = 0; i < MMC_INIT_POLLS; i++) {
        ret = sd_simple_command(card, MMC_APP_CMD, 0,
                                XOS_SD_RSP_R1, &response);
        if (ret < 0) {
            return ret;
        }
        if (!(response & SD_APP_CMD_ACCEPTED)) {
            return -EOPNOTSUPP;
        }
        ret = sd_simple_command(card, SD_APP_OP_COND,
                                  MMC_OCR_VOLTAGES | MMC_OCR_SECTOR_MODE,
                                  XOS_SD_RSP_R3, &ocr);
        if (ret < 0) {
            return ret;
        }
        if (ocr & MMC_OCR_BUSY) {
            break;
        }
        card->host->ops->delay_us(card->host, 1000U);
    }
    if (i == MMC_INIT_POLLS) {
        return -EIO;
    }
    if (!(ocr & MMC_OCR_SECTOR_MODE) || !(ocr & MMC_OCR_VOLTAGES)) {
        return -EOPNOTSUPP;
    }
    ret = sd_simple_command(card, MMC_ALL_SEND_CID, 0,
                              XOS_SD_RSP_R2, NULL);
    if (ret < 0) {
        return ret;
    }
    ret = sd_simple_command(card, SD_SEND_RELATIVE_ADDR, 0,
                            XOS_SD_RSP_R6, &response);
    if (ret < 0) {
        return ret;
    }
    card->rca = response >> 16;
    if (!card->rca) {
        return -EIO;
    }
    cmd.opcode = MMC_SEND_CSD;
    cmd.argument = (uint32)card->rca << 16;
    cmd.response_type = XOS_SD_RSP_R2;
    ret = sd_command(card, &cmd);
    if (ret < 0) {
        return ret;
    }
    /* CSD v2: C_SIZE[69:48], capacity = (C_SIZE + 1) * 512 KiB.
     * Use 64 bits: a 2 TiB SDXC card has 2^32 sectors. */
    if ((cmd.response[0] >> 30) != 1U ||
        ((cmd.response[1] >> 16) & 0xfU) != 9U) {
        return -EOPNOTSUPP;
    }
    card->sector_count = (((uint64)(cmd.response[1] & 0x3fU) << 16) |
                          (cmd.response[2] >> 16)) + 1U;
    card->sector_count *= 1024U;
    card->read_only = card->host->read_only ||
                      (cmd.response[3] & ((1U << 13) | (1U << 12)));
    ret = sd_simple_command(card, MMC_SELECT_CARD,
                              (uint32)card->rca << 16,
                              XOS_SD_RSP_R1B, NULL);
    if (ret < 0) {
        return ret;
    }
    ret = sd_wait_ready(card);
    if (ret < 0) {
        return ret;
    }
    if (card->host->ops->set_clock != NULL) {
        ret = card->host->ops->set_clock(card->host, 25000000U);
        if (ret < 0) {
            return ret;
        }
    }
    return 0;
}

static int sd_transfer(xos_block_device_t *bdev, uint64 sector,
                         void *buffer, uint32 count, int write)
{
    xos_sd_card_t *card = bdev->private_data;
    uint8 *cursor = buffer;
    uint32 i;
    int ret;

    if (card == NULL || !card->present) {
        return -ENODEV;
    }
    if (buffer == NULL || count == 0 || sector >= card->sector_count ||
        count > card->sector_count - sector) {
        return -EINVAL;
    }
    if (write && bdev->flags & XOS_BLOCKDEV_READ_ONLY) {
        return -EROFS;
    }
    for (i = 0; i < count; i++) {
        xos_sd_command_t cmd = {0};

        cmd.opcode = write ? MMC_WRITE_BLOCK : MMC_READ_SINGLE_BLOCK;
        cmd.argument = (uint32)(sector + i);
        cmd.response_type = XOS_SD_RSP_R1;
        cmd.data = cursor + (size_t)i * XOS_SD_SECTOR_SIZE;
        cmd.data_length = XOS_SD_SECTOR_SIZE;
        cmd.data_write = write;
        ret = sd_command(card, &cmd);
        if (ret < 0) {
            return ret;
        }
        if (write) {
            ret = sd_wait_ready(card);
            if (ret < 0) {
                return ret;
            }
        }
    }
    return 0;
}

static int sd_read_sectors(xos_block_device_t *bdev, uint64 sector,
                             void *buffer, uint32 count)
{
    return sd_transfer(bdev, sector, buffer, count, 0);
}

static int sd_write_sectors(xos_block_device_t *bdev, uint64 sector,
                              const void *buffer, uint32 count)
{
    return sd_transfer(bdev, sector, (void *)buffer, count, 1);
}

static int sd_flush(xos_block_device_t *bdev)
{
    xos_sd_card_t *card = bdev->private_data;

    if (card == NULL || !card->present) {
        return -ENODEV;
    }
    /* Default-speed SD writes complete synchronously; no cache is enabled. */
    return sd_wait_ready(card);
}

static const xos_block_device_ops_t sd_block_ops = {
    .read_sectors = sd_read_sectors,
    .write_sectors = sd_write_sectors,
    .flush = sd_flush,
};

int xos_sd_attach_next(xos_sd_card_t *card, xos_sd_host_t *host)
{
    static uint32 next_card;
    char name[] = "mmcblk0";
    int ret;

    if (next_card >= XOS_SD_MAX_CARDS) {
        return -ENOSPC;
    }
    name[6] += next_card;
    ret = xos_sd_attach(card, host, name, (240U + next_card) << 20);
    if (ret == 0) {
        next_card++;
    }
    return ret;
}

int xos_sd_attach(xos_sd_card_t *card, xos_sd_host_t *host,
                  const char *name, devno_t devno)
{
    xos_block_device_t *bdev;
    int ret;

    if (card == NULL || host == NULL || host->ops == NULL ||
        host->ops->request == NULL || host->ops->delay_us == NULL ||
        name == NULL || name[0] == '\0') {
        return -EINVAL;
    }
    if (card->present) {
        return -EBUSY;
    }
    memset(card, 0, sizeof(*card));
    card->host = host;
    ret = sd_identify(card);
    if (ret < 0) {
        card->host = NULL;
        return ret;
    }
    bdev = xos_disk_to_block(&card->disk);
    xos_blockdev_init_device(bdev, name, devno, XOS_SD_SECTOR_SIZE,
                             card->sector_count,
                             card->read_only ? XOS_BLOCKDEV_READ_ONLY : 0,
                             &sd_block_ops, card);
    card->disk.max_partition_count = XOS_PARTITION_MAX;
    card->present = 1; /* Partition scan uses the block callbacks. */
    ret = xos_blockdev_add_disk(&card->disk);
    if (ret < 0) {
        card->present = 0;
        card->host = NULL;
        return ret;
    }
    return 0;
}

int xos_sd_detach(xos_sd_card_t *card)
{
    int ret;

    if (card == NULL || !card->present) {
        return -ENODEV;
    }
    ret = xos_blockdev_del_disk(&card->disk);
    if (ret < 0) {
        return ret;
    }
    card->present = 0;
    card->host = NULL;
    return 0;
}
