/* ============================================================
 *          CACHE DE PAGINAS (LRU / STEAL / NO-FORCE)
 * ============================================================
 *
 * Politicas adotadas:
 *   - STEAL:    uma pagina suja (dirty) PODE ser expulsa do cache
 *               antes do fim da transacao/programa, desde que seja
 *               gravada em disco imediatamente antes da expulsao.
 *   - NO-FORCE: uma pagina suja NAO precisa ser gravada em disco
 *               no momento em que e' solta (unpin); a gravacao so
 *               acontece quando a pagina e' expulsa ou
 *               quando descarregar() e' chamada explicitamente.
 *
 * Substituicao de paginas: algoritmo LRU (Least Recently Used) -
 * dentre os frames sem fixacoes, expulsa-se sempre aquele cuja
 * pagina foi usada ha mais tempo.
 */

#ifndef CACHE
#define CACHE

#include "page.c"

#ifndef NUM_FRAMES
#define NUM_FRAMES 128   // capacidade do cache: numero de frames (paginas) em memoria
#endif                 // pode ser sobrescrita em tempo de compilacao (ex.: -DNUM_FRAMES=3),
                        // o que os testes de aceitacao usam para variar a capacidade do cache
typedef struct {
    int pagina;                            // numero da pagina contida no frame (-1 = frame livre)
    unsigned char dados[TAMANHO_PAGINA];   // conteudo da pagina, em memoria
    int fixacoes;                          // contador de fixacoes (pin count); >0 impede expulsao
    int suja;                              // 1 se a pagina foi modificada e ainda nao gravada (dirty)
    long ultimo_uso;                       // "relogio" logico usado pelo algoritmo LRU
} Frame;

typedef struct {
    Frame frames[NUM_FRAMES];
    int capacidade;   // numero total de frames do cache
    int uso;          // numero de frames atualmente ocupados (paginas residentes)
    long relogio;      // contador logico, incrementado a cada acesso, usado para o LRU
    long acertos;      // numero de acertos (cache hits)
    long faltas;      // numero de faltas (cache misses)
} CachePaginas;

static CachePaginas cache = { .capacidade = NUM_FRAMES };

static int cache_inicializado = 0;

// Inicializa (uma unica vez) todos os frames do cache como vazios
static void inicializar_cache(void) {
    if (cache_inicializado) {
        return;
    }
    for (int i = 0; i < NUM_FRAMES; i++) {
        cache.frames[i].pagina = -1;
        cache.frames[i].fixacoes = 0;
        cache.frames[i].suja = 0;
        cache.frames[i].ultimo_uso = 0;
        memset(cache.frames[i].dados, 0, TAMANHO_PAGINA);
    }
    cache.uso = 0;
    cache.relogio = 0;
    cache.acertos = 0;
    cache.faltas = 0;
    cache_inicializado = 1;
}

// Procura o indice do frame que contem a pagina n. Retorna -1 se a pagina nao estiver em cache.
static int buscar_frame(int n) {
    for (int i = 0; i < cache.capacidade; i++) {
        if (cache.frames[i].pagina == n) {
            return i;
        }
    }
    return -1;
}

/*
 descarregar(n)
 Grava em disco o conteudo do frame que contem a pagina n, caso essa pagina esteja
 suja (dirty). Se a pagina nao estiver em cache, ou nao estiver suja, nao faz nada.
 Apos gravar com sucesso, o frame deixa de estar sujo.
 Retorna 0 em caso de sucesso (inclusive quando nao havia nada a gravar),
 ou -1 em caso de erro de escrita.
*/

int descarregar(int n) {
    inicializar_cache();

    int idx = buscar_frame(n);
    if (idx == -1) {
        return 0; // pagina nao esta em cache: nada a descarregar
    }
    if (!cache.frames[idx].suja) {
        return 0; // pagina limpa: nada a gravar
    }

    if (escrever_pagina(n, cache.frames[idx].dados, TAMANHO_PAGINA) != 0) {
        fprintf(stderr, "Erro: falha ao descarregar a pagina %d para o disco\n", n);
        return -1;
    }

    cache.frames[idx].suja = 0;
    return 0;
}

/*
 expulsar()
 Escolhe, entre os frames sem fixacoes (fixacoes == 0), aquele cuja pagina foi usada
 ha mais tempo (menor 'ultimo_uso'), segundo o algoritmo LRU, e libera esse frame.

 Politica STEAL: se a pagina escolhida estiver suja, ela e' gravada em disco
 (via descarregar) ANTES de o frame ser liberado - nunca se expulsa uma pagina
 suja sem antes grava-la.

 Retorna o indice do frame liberado (pronto para reuso), ou -1 se nao houver
 nenhum frame elegivel para expulsao (todos os frames estao fixados).*/
static int expulsar(void) {
    int idx_vitima = -1;
    long menor_uso = 0;

    for (int i = 0; i < cache.capacidade; i++) {
        if (cache.frames[i].pagina == -1) {
            continue; // frame vazio: nao ha pagina para expulsar aqui
        }
        if (cache.frames[i].fixacoes > 0) {
            continue; // pagina fixada nunca pode ser expulsa
        }
        if (idx_vitima == -1 || cache.frames[i].ultimo_uso < menor_uso) {
            idx_vitima = i;
            menor_uso = cache.frames[i].ultimo_uso;
        }
    }

    if (idx_vitima == -1) {
        fprintf(stderr, "Erro: cache cheio e nao ha frames elegiveis para expulsao (todos fixados)\n");
        return -1;
    }

    // STEAL: garante a gravacao de uma pagina suja antes de expulsa-la
    if (cache.frames[idx_vitima].suja) {
        if (descarregar(cache.frames[idx_vitima].pagina) != 0) {
            fprintf(stderr, "Erro: falha ao gravar pagina suja %d antes da expulsao\n",
                    cache.frames[idx_vitima].pagina);
            return -1;
        }
    }

    cache.frames[idx_vitima].pagina = -1;
    cache.frames[idx_vitima].suja = 0;
    cache.frames[idx_vitima].fixacoes = 0;
    cache.uso--;

    return idx_vitima;
}

/*
 fixar(n)
 "fixa" (pin) a pagina n no cache e retorna um ponteiro para o seu buffer de
 TAMANHO_PAGINA bytes, trazendo-a do disco caso ainda nao esteja em memoria.

 - ACERTO (hit): se a pagina ja estiver em algum frame, apenas incrementa o
   contador de fixacoes e devolve A MESMA REFERENCIA (o mesmo ponteiro) ja
   associada a essa pagina - nunca uma copia nova.
 - FALTA (miss): procura um frame livre; se nao houver nenhum (uso == capacidade),
   chama expulsar() para liberar um frame pelo algoritmo LRU, respeitando as
   politicas STEAL/NO-FORCE, e entao le a pagina do disco para esse frame.

 Retorna NULL em caso de erro (numero de pagina invalido, ou cache cheio com
 todos os frames fixados, ou falha de leitura em disco).*/
unsigned char *fixar(int n) {
    inicializar_cache();

    if (n < 0 || n >= total_paginas_alocadas()) {
        fprintf(stderr, "Erro: tentativa de fixa pagina invalida (%d)\n", n);
        return NULL;
    }

    int idx = buscar_frame(n);
    if (idx != -1) {
        // ACERTO: a pagina ja esta em cache -> devolve a mesma referencia
        cache.acertos++;
        cache.frames[idx].fixacoes++;
        cache.frames[idx].ultimo_uso = ++cache.relogio;
        return cache.frames[idx].dados;
    }

    // FALTA: a pagina precisa ser trazida do disco
    cache.faltas++;

    if (cache.uso >= cache.capacidade) {
        idx = expulsar();
        if (idx == -1) {
            return NULL; // cache cheio, todos os frames fixados
        }
    } else {
        for (int i = 0; i < cache.capacidade; i++) {
            if (cache.frames[i].pagina == -1) {
                idx = i;
                break;
            }
        }
    }

    if (ler_pagina(n, cache.frames[idx].dados, TAMANHO_PAGINA) != 0) {
        fprintf(stderr, "Erro: falha ao carregar a pagina %d no cache\n", n);
        return NULL;
    }

    cache.frames[idx].pagina = n;
    cache.frames[idx].suja = 0;
    cache.frames[idx].fixacoes = 1;
    cache.frames[idx].ultimo_uso = ++cache.relogio;
    cache.uso++;

    return cache.frames[idx].dados;
}

/*
 soltar(n, suja)
 "Solta" (unpin) a pagina n, decrementando seu contador de fixacoes em 1.
 O parametro 'suja' indica se a pagina foi modificada enquanto estava fixada:
 se for diferente de 0, o frame passa a ser marcado como sujo (dirty).

 Politica NO-FORCE: soltar uma pagina suja NAO a grava em disco imediatamente;
 a gravacao so ocorre quando o frame e' expulso (expulsa) ou quando
 descarregar() e' chamada explicitamente.

 Retorna 0 em caso de sucesso, ou -1 em caso de erro (pagina nao esta em cache,
 ou ja estava com o contador de fixacoes em zero).*/
int soltar(int n, int suja) {
    inicializar_cache();

    int idx = buscar_frame(n);
    if (idx == -1) {
        fprintf(stderr, "Erro: tentativa de soltar a pagina %d, que nao esta em cache\n", n);
        return -1;
    }
    if (cache.frames[idx].fixacoes <= 0) {
        fprintf(stderr, "Erro: pagina %d ja estava solta (fixacoes == 0)\n", n);
        return -1;
    }

    cache.frames[idx].fixacoes--;
    if (suja) {
        cache.frames[idx].suja = 1; // NO-FORCE: apenas marca; nao grava agora
    }
    return 0;
}

/*
 descarregar_todo_cache()
 Grava em disco todas as paginas sujas (dirty) atualmente residentes no cache.
 As paginas continuam em cache (nao sao expulsas), apenas deixam de estar sujas.
 Paginas fixadas tambem sao gravadas, pois a gravacao nao altera o conteudo do frame.

 Em caso de falha ao gravar uma pagina, tenta gravar as demais mesmo assim,
 para minimizar a perda de dados.

 Retorna 0 se todas as paginas sujas foram gravadas com sucesso,
 ou -1 se ao menos uma gravacao falhou.*/
int descarregar_todo_cache(void) {
    inicializar_cache();

    int status = 0;

    for (int i = 0; i < cache.capacidade; i++) {
        if (cache.frames[i].pagina == -1) {
            continue; // frame vazio
        }
        if (descarregar(cache.frames[i].pagina) != 0) {
            status = -1; // segue tentando as demais paginas
        }
    }

    return status;
}

/*
 reiniciar_cache()
 Devolve o cache ao estado inicial: todos os frames vazios, sem fixacoes,
 sem paginas sujas, e com o relogio LRU e as estatisticas (acertos/faltas) zerados.

 Antes de esvaziar, grava em disco as paginas sujas (descarregar_todo_cache),
 para nao perder modificacoes (coerente com NO-FORCE: o cache e' o unico lugar
 onde essas alteracoes existem ate a gravacao).

 Nao reinicia se:
   - alguma pagina ainda estiver fixada (os ponteiros devolvidos por fixar()
     ficariam invalidos); ou
   - a gravacao de alguma pagina suja falhar (para nao descartar dados).
 Nesses casos o cache permanece intacto.

 Retorna 0 em caso de sucesso, ou -1 em caso de erro.*/
int reiniciar_cache(void) {
    inicializar_cache();

    for (int i = 0; i < cache.capacidade; i++) {
        if (cache.frames[i].pagina != -1 && cache.frames[i].fixacoes > 0) {
            fprintf(stderr, "Erro: nao e' possivel reiniciar o cache; pagina %d ainda esta fixada\n",
                    cache.frames[i].pagina);
            return -1;
        }
    }

    if (descarregar_todo_cache() != 0) {
        fprintf(stderr, "Erro: falha ao gravar paginas sujas; cache nao foi reiniciado\n");
        return -1;
    }

    cache_inicializado = 0;   // forca a reexecucao da inicializacao
    inicializar_cache();       // zera frames, uso, relogio, acertos e faltas

    return 0;
}

/*Imprime as estatisticas atuais do cache: capacidade, uso, acertos e faltas.*/
void imprimir_estatisticas_cache(void) {
    printf("[cache] capacidade=%d uso=%d acertos=%ld faltas=%ld\n",
           cache.capacidade, cache.uso, cache.acertos, cache.faltas);
}

#ifdef CACHE_MAIN // Compilar com -DCACHE_MAIN e DNUM_FRAMES=3

static void imprimir_frames_atuais(void) {
    for (int i = 0; i < cache.capacidade; i++) {
        if (cache.frames[i].pagina == -1) {
            printf("  Frame %d: [VAZIO]\n", i);
        } else {
            printf("  Frame %d: pagina=%d | suja=%d | fixacoes=%d | ultimo_uso=%ld\n",
                   i,
                   cache.frames[i].pagina,
                   cache.frames[i].suja,
                   cache.frames[i].fixacoes,
                   cache.frames[i].ultimo_uso);
        }
    }
}

/*
 * Simulacao e analise do cache de paginas (3 frames, LRU / STEAL / NO-FORCE)
 * Sequencia de acessos: 1, 2, 3, 1, 4, 2, 5, 1, 2, 3
 *
 * Premissas do cenario:
 * - Capacidade do cache: 3 frames (NUM_FRAMES = 3), inicialmente vazios.
 * - Politica de substituicao: LRU (expulsa o frame sem fixacoes com menor 'ultimo_uso').
 * - Politica STEAL: frame sujo (suja == 1) escolhido para expulsao e' gravado em disco
 *   antes de ser liberado.
 * - Politica NO-FORCE: soltar(pag, 1) marca a pagina como suja na memoria, mas NAO
 *   grava em disco imediatamente; a gravacao so ocorre na expulsao (STEAL) ou em
 *   descarregar() / descarregar_todo_cache() / reiniciar_cache().
 * - As paginas 2 e 5 sao modificadas em memoria quando entram como falta.
 *
 * Passo a passo da execucao:
 *  1) Acesso 1 -> FALTA  (faltas = 1): carrega pag 1 no Frame 0 (u=1).
 *  2) Acesso 2 -> FALTA  (faltas = 2): carrega pag 2 no Frame 1 (u=2); e' alterada e
 *     marcada como suja (NO-FORCE: sem escrita em disco agora).
 *  3) Acesso 3 -> FALTA  (faltas = 3): carrega pag 3 no Frame 2 (u=3).
 *  4) Acesso 1 -> ACERTO (faltas = 3): pag 1 ja esta no Frame 0; atualiza u=4.
 *  5) Acesso 4 -> FALTA  (faltas = 4): cache cheio; menor 'ultimo_uso' e' pag 2 (u=2,
 *     Frame 1), que esta suja. Pela politica STEAL, ocorre a 1a ESCRITA EM DISCO
 *     (grava pag 2) antes da expulsao; pag 4 entra no Frame 1 (u=5, limpa).
 *  6) Acesso 2 -> FALTA  (faltas = 5): cache cheio; menor 'ultimo_uso' e' pag 3 (u=3,
 *     Frame 2), que esta limpa (sem escrita). Pag 2 e' recarregada no Frame 2 (u=6),
 *     alterada e marcada como suja novamente (NO-FORCE: sem escrita agora).
 *  7) Acesso 5 -> FALTA  (faltas = 6): cache cheio; menor 'ultimo_uso' e' pag 1 (u=4,
 *     Frame 0), que esta limpa (sem escrita). Pag 5 entra no Frame 0 (u=7), e'
 *     alterada e marcada como suja (NO-FORCE: sem escrita agora).
 *  8) Acesso 1 -> FALTA  (faltas = 7): cache cheio; menor 'ultimo_uso' e' pag 4 (u=5,
 *     Frame 1), que esta limpa (sem escrita). Pag 1 entra no Frame 1 (u=8, limpa).
 *  9) Acesso 2 -> ACERTO (faltas = 7): pag 2 ja esta no Frame 2; atualiza u=9
 *     (continua suja; NO-FORCE nao grava neste momento).
 * 10) Acesso 3 -> FALTA  (faltas = 8): cache cheio; menor 'ultimo_uso' e' pag 5 (u=7,
 *     Frame 0), que esta suja. Pela politica STEAL, ocorre a 2a ESCRITA EM DISCO
 *     (grava pag 5) antes da expulsao; pag 3 entra no Frame 0 (u=10, limpa).
 *
 * Resumo ao fim da sequencia:
 * - Total de faltas: 8 (e 2 acertos).
 * - Estado final dos frames:
 *     Frame 0: pagina 3 (limpa, ultimo_uso = 10)
 *     Frame 1: pagina 1 (limpa, ultimo_uso = 8)
 *     Frame 2: pagina 2 (suja,  ultimo_uso = 9)
 * - Paginas 2 e 5 foram alteradas? Sim, ambas foram modificadas e marcadas sujas.
 * - Total de escritas em disco durante a sequencia: 2 escritas (ambas por STEAL
 *   na expulsao de vitimas sujas: pag 2 no 5o acesso e pag 5 no 10o acesso).
 *   Nota: a pag 2 permanece suja no cache ao final (NO-FORCE) e so sera gravada
 *   se houver expulsao futura ou chamada a descarregar()/descarregar_todo_cache()/
 *   reiniciar_cache().
 */
 
int main(void) {
    const char *arquivo_teste = "test_cache.dat";
    const int sequencia[] = {1, 2, 3, 1, 4, 2, 5, 1, 2, 3};
    const int qtd_acessos = (int)(sizeof(sequencia) / sizeof(sequencia[0]));
    int faltas_esperadas = 0;

    remove(arquivo_teste);
    if (configurar_arquivo(arquivo_teste) != 0) {
        return EXIT_FAILURE;
    }

    /* Garante paginas 0..5 alocadas no arquivo de dados (total 6 paginas) */
    while (total_paginas_alocadas() < 6) {
        if (alocar_pagina() < 0) {
            remove(arquivo_teste);
            return EXIT_FAILURE;
        }
    }
    if (sincronizar_dados() != 0) {
        remove(arquivo_teste);
        return EXIT_FAILURE;
    }

    reiniciar_cache();
    printf("=== Simulacao de Cache (capacidade=%d, total_acessos=%d) ===\n",
           cache.capacidade, qtd_acessos);

    for (int i = 0; i < qtd_acessos; i++) {
        int pag = sequencia[i];
        long faltas_antes = cache.faltas;

        unsigned char *buf = fixar(pag);
        if (!buf) {
            fprintf(stderr, "Erro no passo %d ao fixar pagina %d\n", i + 1, pag);
            remove(arquivo_teste);
            return EXIT_FAILURE;
        }

        int foi_falta = (cache.faltas > faltas_antes);
        if (foi_falta) {
            faltas_esperadas++;
        }

        /* Altera as paginas 2 e 5 na primeira vez que entram como faltas */
        int marcar_suja = 0;
        if (foi_falta && (pag == 2 || pag == 5)) {
            buf[TAMANHO_CABECALHO] = (unsigned char)(buf[TAMANHO_CABECALHO] + 1);
            marcar_suja = 1;
        }

        if (soltar(pag, marcar_suja) != 0) {
            fprintf(stderr, "Erro no passo %d ao soltar pagina %d\n", i + 1, pag);
            remove(arquivo_teste);
            return EXIT_FAILURE;
        }

        printf("Passo %2d | Acesso pag %d -> %s (faltas=%ld)%s\n",
               i + 1,
               pag,
               foi_falta ? "FALTA " : "ACERTO",
               cache.faltas,
               marcar_suja ? " [alterada -> suja=1]" : "");
    }

    printf("\n--- Estado final ao fim da sequencia ---\n");
    printf("Total de faltas contadas: %d\n", faltas_esperadas);
    imprimir_estatisticas_cache();
    imprimir_frames_atuais();

    remove(arquivo_teste);
    return EXIT_SUCCESS;
}
#endif // CACHE_MAIN  

#endif // CACHE 
