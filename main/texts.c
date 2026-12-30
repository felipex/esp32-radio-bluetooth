#include "texts.h"

static const char *const s_speaker_events[] = {
    [BT_SPEAKER_PAIRING_FAILED]    = "pareamento falhou",
    [BT_SPEAKER_LINK_UP]           = "sinal com a caixa estabelecido",
    [BT_SPEAKER_NO_ANSWER]         = "a caixa não respondeu",
    [BT_SPEAKER_LINK_LOST]         = "sinal perdido",
    [BT_SPEAKER_CLOSED_BY_SPEAKER] = "a caixa encerrou a conexão",
    [BT_SPEAKER_TURNING_OFF]       = "a caixa encerrou a conexão: desligando ou sem recursos",
    [BT_SPEAKER_LINK_CLOSED]       = "sinal encerrado",
    [BT_SPEAKER_CONNECTED]         = "caixa conectada",
    [BT_SPEAKER_DISCONNECTED]      = "caixa desconectada",
    [BT_SPEAKER_ATTEMPT_TIMEOUT]   = "tentativa de conexão sem resultado",
    [BT_SPEAKER_NOT_READY]         = "a caixa não está pronta para tocar",
    [BT_SPEAKER_STARTED]           = "música iniciada",
    [BT_SPEAKER_START_REFUSED]     = "a caixa recusou o início da música",
    [BT_SPEAKER_START_TIMEOUT]     = "a caixa não confirmou o início da música",
    [BT_SPEAKER_SUSPENDED]         = "a caixa pausou a música",
    [BT_SPEAKER_STALLED]           = "a música parou de ser enviada",
    [BT_SPEAKER_RECONNECTING]      = "refazendo a conexão",
    [BT_SPEAKER_STUCK]             = "o Bluetooth travou",
};

static const char *const s_radio_errors[] = {
    [RADIO_OK]            = "",
    [RADIO_NO_ANSWER]     = "A rádio não respondeu",
    [RADIO_REFUSED]       = "A rádio recusou a conexão",
    [RADIO_BAD_ADDRESS]   = "Endereço inválido",
    [RADIO_NEEDS_HTTPS]   = "Esta rádio exige https, que a placa não suporta",
    [RADIO_NOT_SUPPORTED] = "Formato não suportado: só MP3 a 44,1 kHz",
};

#define TEXT_OF(texts, i, unknown) \
    ((i) < sizeof(texts) / sizeof((texts)[0]) && (texts)[i] != NULL ? (texts)[i] : (unknown))

const char *speaker_event_text(bt_speaker_event_t event)
{
    return TEXT_OF(s_speaker_events, event, "evento desconhecido");
}

const char *radio_error_text(radio_error_t error)
{
    return TEXT_OF(s_radio_errors, error, "Erro desconhecido");
}
