#pragma once
#include "sd_gate.h"
#ifdef ESP_PLATFORM
#include "sdmmc_cmd.h"
#include "sd_protocol_defs.h"
#endif

// Installed once on the mounted 7B card, never on the shared host driver.
// In IDF 5.5.5 a successful data command can mask an error from CMD13.
// Stop subsequent commands as well as future diskio calls: the host may
// split an unaligned transfer into several commands in the same call.
static esp_err_t (*hc_card_tx)(int,sdmmc_command_t *);
static uint32_t hc_card_address;
static esp_err_t hc_checked_tx(int slot,sdmmc_command_t *cmd) {
    if(slot!=0) return hc_card_tx(slot,cmd);
    if(hc_sd_failure()) return ESP_ERR_INVALID_STATE;
    // ACMD13 (data) is not CMD13 (card status).
    const bool status=cmd->opcode==MMC_SEND_STATUS && cmd->data==NULL &&
        SCF_CMD(cmd->flags)==SCF_CMD_AC && cmd->arg==hc_card_address;
    esp_err_t result=hc_card_tx(slot,cmd);
    if(status && (result!=ESP_OK || cmd->error!=ESP_OK)) hc_sd_abort();
    return result;
}
static bool hc_watch_status(sdmmc_card_t *card) {
    if(!card || card->host.slot!=0 || !card->host.do_transaction ||
       !card->rca || hc_card_tx || hc_sd_failure()) return false;
    hc_card_address=MMC_ARG_RCA((uint32_t)card->rca);
    hc_card_tx=card->host.do_transaction;
    card->host.do_transaction=hc_checked_tx;
    return true;
}
