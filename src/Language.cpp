#include "Language.h"

namespace Lang {

    Language active = Language::English; // the neutral default: the installer is public, and a fresh board could be flashed by anyone

    namespace {

        constexpr size_t COUNT = static_cast<size_t>(Str::Count);

        // Rows are in Language order (English, Portuguese, Italian); columns in Str order. Keep them
        // in step with the enum - a misaligned row silently shows the wrong word rather than failing
        // to build, which is the one way this file can go wrong.
        const char* const TABLE[3][COUNT] = {

            // --- English -------------------------------------------------------------------
            {
                "Aircraft Info", "Callsign", "Country", "Origin", "Destination",
                "Baro Alt", "Velocity", "Track", "Vert Rate", "Category",
                "< Back", "Signal lost for ",

                "Data sources", "Aircraft (ADS-B):", "Weather:", "Cancel", "Save",

                "Reconnect WiFi?", "Restarts and reconnects.", "Ticked: password needed.",
                "Forget all networks",

                "NEW VERSION", "You have v", "Download at:",

                "N", "S", "E", "W",
            },

            // --- Portuguese ----------------------------------------------------------------
            {
                "Dados do Aviao", "Indicativo", "Pais", "Origem", "Destino",
                "Alt Baro", "Velocidade", "Rumo", "Vel Vertical", "Categoria",
                "< Voltar", "Sinal perdido para ",

                "Fontes de dados", "Avioes (ADS-B):", "Tempo:", "Cancelar", "Salvar",

                "Reconectar WiFi?", "Reinicia e reconecta.", "Marcado: pedira a senha.",
                "Esquecer todas as redes",

                "NOVA VERSAO", "Voce tem a v", "Baixe em:",

                "N", "S", "L", "O", // Leste, Oeste
            },

            // --- Italian -------------------------------------------------------------------
            {
                "Dati Aereo", "Indicativo", "Paese", "Origine", "Destinazione",
                "Alt Baro", "Velocita", "Rotta", "Vel Verticale", "Categoria",
                "< Indietro", "Segnale perso per ",

                "Origini dati", "Aerei (ADS-B):", "Meteo:", "Annulla", "Salva",

                "Riconnettere WiFi?", "Riavvia e riconnette.", "Spuntato: serve la password.",
                "Dimentica tutte le reti",

                "NUOVA VERSIONE", "Hai la v", "Scarica su:",

                "N", "S", "E", "O", // Est, Ovest - note this differs from English only in the West
            },
        };

        // 8 points, clockwise from North. Same rule as the four letters above.
        const char* const WIND[3][8] = {
            { "N", "NE", "E", "SE", "S", "SW", "W", "NW" }, // English
            { "N", "NE", "L", "SE", "S", "SO", "O", "NO" }, // Portuguese
            { "N", "NE", "E", "SE", "S", "SO", "O", "NO" }, // Italian
        };

    }

    void Initialise(const String& stored)
    {
        if (stored == "pt")      active = Language::Portuguese;
        else if (stored == "it") active = Language::Italian;
        else                     active = Language::English;
    }

    const char* T(Str id)
    {
        return TABLE[static_cast<size_t>(active)][static_cast<size_t>(id)];
    }

    const char* WindPoint(int index)
    {
        if (index < 0 || index > 7) index = 0;
        return WIND[static_cast<size_t>(active)][index];
    }

}
