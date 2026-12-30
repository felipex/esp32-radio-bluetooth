#include "speaker_events.h"

static const char *const s_texts[] = {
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

const char *speaker_event_text(bt_speaker_event_t event)
{
    return event < sizeof(s_texts) / sizeof(s_texts[0]) && s_texts[event] != NULL ? s_texts[event] : "evento desconhecido";
}
