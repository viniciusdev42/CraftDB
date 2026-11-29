/*
 * Teste de Aceitacao 1
 * ---------------------
 * Cenario: cache com 128 frames (capacidade padrao de cache.c).
 *
 * Verifica que MULTIPLAS leituras (fixar) da MESMA pagina resultam em uma
 * UNICA leitura fisica em disco: a primeira fixar() deve ser falta (miss) e
 * disparar exatamente 1 leitura em disco; todas as fixacoes seguintes da
 * mesma pagina devem ser acertos (hits), sem tocar o disco novamente, e
 * devem devolver sempre a MESMA referencia de buffer.
 *
 * Este teste inclui cache.c diretamente (em vez de linkar como biblioteca)
 * para ter acesso a estrutura interna 'cache' e a 'buscar_frame()', o que
 * permite verificacoes mais rigorosas do que apenas observar o retorno
 * de fixar(). CRAFT_DB_TESTE_SEM_MAIN suprime o main() de demonstracao
 * de cache.c para que este arquivo possa definir o seu proprio.
 */

#include "../../modules/storage/cache.c"

static int testes_totais = 0;
static int testes_ok = 0;

#define VERIFICA(cond, msg) do { \
    testes_totais++; \
    if (cond) { testes_ok++; printf("  [OK]     %s\n", msg); } \
    else      { printf("  [FALHOU] %s\n", msg); } \
} while (0)

int main(void) {
    remove(ARQUIVO_DB); /* garante um banco de dados limpo antes do teste */

    printf("=== Teste 1: multiplas leituras da mesma pagina => uma unica leitura de disco (4 frames) ===\n");

    VERIFICA(cache.capacidade == 128, "capacidade do cache e 128 (padrao)");

    /* Prepara, sem usar o cache, uma pagina em disco com um registro conhecido */
    int pagina_alvo = alocar_pagina();
    VERIFICA(pagina_alvo >= 0, "pagina de teste alocada com sucesso");

    Registro original = { .id = 7, .valor = 777 };
    unsigned char bytes[TAMANHO_REGISTRO];
    serializar_registro(&original, bytes);

    unsigned char pg[TAMANHO_PAGINA];
    memset(pg, 0, TAMANHO_PAGINA);
    memcpy(pg + TAMANHO_CABECALHO, bytes, TAMANHO_REGISTRO);
    VERIFICA(escrever_pagina(pagina_alvo, pg, TAMANHO_PAGINA) == 0,
              "pagina de teste gravada diretamente em disco (fora do cache)");

    long leituras_antes = contador_leituras_disco;

    /* Primeira fixacao: deve ser FALTA e causar exatamente 1 leitura fisica */
    unsigned char *ref1 = fixar(pagina_alvo);
    VERIFICA(ref1 != NULL, "primeira fixacao da pagina retornou um buffer valido");
    VERIFICA(cache.faltas == 1, "primeira fixacao contabilizou 1 falta (miss) no cache");
    VERIFICA(contador_leituras_disco == leituras_antes + 1,
              "primeira fixacao realizou exatamente 1 leitura fisica em disco");
    soltar(pagina_alvo, 0);

    /* Multiplas fixacoes adicionais da MESMA pagina (10x) */
    unsigned char *ultima_ref = NULL;
    int todas_mesma_ref = 1;
    for (int i = 0; i < 10; i++) {
        unsigned char *ref = fixar(pagina_alvo);
        if (ref == NULL) { todas_mesma_ref = 0; break; }
        if (i == 0) {
            ultima_ref = ref;
        } else if (ref != ultima_ref) {
            todas_mesma_ref = 0;
        }
        soltar(pagina_alvo, 0);
    }

    VERIFICA(todas_mesma_ref && ultima_ref == ref1,
              "todas as 10 fixacoes adicionais devolveram a MESMA referencia da primeira");
    VERIFICA(contador_leituras_disco == leituras_antes + 1,
              "apos 10 fixacoes adicionais da mesma pagina, o total de leituras fisicas em disco continua sendo 1");
    VERIFICA(cache.faltas == 1, "o numero total de faltas (misses) do cache continua 1");
    VERIFICA(cache.acertos == 10, "as 10 fixacoes adicionais foram todas contabilizadas como acertos (hits)");

    /* Confirma que o conteudo continua correto apos tantos acertos */
    Registro lido;
    desserializar_registro(ref1 + TAMANHO_CABECALHO, &lido);
    VERIFICA(lido.id == 7 && lido.valor == 777, "o conteudo lido via cache permanece correto (id=7, valor=777)");

    printf("Resultado: %d/%d verificacoes passaram.\n", testes_ok, testes_totais);
    return (testes_ok == testes_totais) ? 0 : 1;
}
