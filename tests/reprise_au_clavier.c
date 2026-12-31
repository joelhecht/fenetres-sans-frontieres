// Pour test_journal_sans_frappes.c : la reprise de la main au clavier, appelée comme par le crochet.
// Compile entrees.c pour atteindre ses fonctions internes. Rien n'est tenu par l'autre poste : aucune entrée n'est simulée.
#include "../source/windows/entrees.c"

void reprendre_la_main_au_clavier(DWORD touche)
{
    // L'événement tel que Windows le donne ; crochet_clavier entier retiendrait la touche ou l'enverrait à l'autre poste
    const KBDLLHOOKSTRUCT info = { .vkCode = touche };
    InterlockedExchange(&autre_a_agi, 1);
    OrigineReprise origine = origine_clavier(&info);
    reprendre_la_main(&origine);
    vider_traces_clavier();
}
