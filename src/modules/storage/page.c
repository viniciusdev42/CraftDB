#ifndef PAGE
#define PAGE

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L  
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h> /* Gravação em Disco*/ 
#include <fcntl.h>  /* Isolamento entre Páginas */
#include <stddef.h> 
#include <stdint.h>

#define TAMANHO_PAGINA  4096  /* 4KB */
#define TAMANHO_CABECALHO 16  /* 16B */
#ifndef TAM_CHAR 
#define TAM_CHAR 60
#endif
#define TAMANHO_REGISTRO  (TAM_CHAR + 8)   /* 68B */  
#define REGISTROS_POR_PAGINA ((TAMANHO_PAGINA - TAMANHO_CABECALHO) / TAMANHO_REGISTRO) /* 60 */

#define ARQUIVO_CRAFT_DB "craft-db.dat"

#define CAMINHO_ARQUIVO 256

/* Arquivo de dados em uso. Comeca no padrao ARQUIVO_DB e pode ser trocado
   em tempo de execucao por configurar_arquivo(). */

static char ARQUIVO_DB[CAMINHO_ARQUIVO] = ARQUIVO_CRAFT_DB;

/* Struct para operações de serialização e desserialização*/
typedef struct {
    int32_t id;
    int32_t valor;
    char texto[TAM_CHAR + 1];
} Registro;

/*
 configurar_arquivo(caminho)
 Define o arquivo de dados que o Pager passa a usar nas proximas operacoes
 (leitura, escrita, alocacao, sincronizacao). O arquivo nao e' aberto nem criado
 aqui: ele sera criado na primeira escrita/alocacao, se nao existir.

 IMPORTANTE: o cache de paginas nao sabe qual arquivo originou cada frame.
 Antes de trocar de arquivo, quem chama deve descarregar/reiniciar o cache
 (reiniciar_cache()), como ja faz selecionar_arquivo_tabela().

 Retorna 0 em caso de sucesso, ou -1 se o caminho for NULL, vazio ou longo demais.
*/

int configurar_arquivo(const char *caminho) {
    if (caminho == NULL || caminho[0] == '\0') {
        fprintf(stderr, "Erro: caminho de arquivo invalido\n");
        return -1;
    }
    if (strlen(caminho) >= CAMINHO_ARQUIVO) {
        fprintf(stderr, "Erro: caminho de arquivo longo demais (maximo %d caracteres)\n",
                CAMINHO_ARQUIVO - 1);
        return -1;
    }
    strcpy(ARQUIVO_DB, caminho);
    return 0;
}

/* Contador global de leituras físicas de página em disco (incrementado apenas
   dentro de ler_pagina(), em toda leitura bem-sucedida). Serve como uma sonda
   independente das estatísticas do cache, util para testes de aceitação que
   precisam confirmar que uma página foi de fato lida do disco (ou não). */
static long contador_leituras_disco = 0;

/* Funções internas*/
int total_paginas_alocadas(void);
static int      travar_pagina(FILE *f, int n, short tipo_trava);
static int      escrever_pagina_buffer(int n, const unsigned char *buffer);
static void     serializar_uint32_little_endian(uint32_t valor, unsigned char *destino);
static uint32_t desserializar_uint32_little_endian(const unsigned char *origem);

/* Retorna o tamanho do arquivo em bytes */
static long tamanho_arquivo(void) {
    long tamanho = 0;
    FILE *f = fopen(ARQUIVO_DB, "rb");
    if (f != NULL) {
        fseek(f, 0, SEEK_END);
        tamanho = ftell(f);
        fclose(f);
    }
    return tamanho;
}

/*
 Trava (ou destrava) o intervalo de bytes pertencente a pagina n.
 Como a trava cobre apenas os bytes da propria pagina, uma escrita na pagina n 
 nunca disputa nem interfere com os bytes de qualquer outra pagina m != n,
 mesmo havendo acessos concorrentes ao arquivo.
 O tipo_trava deve ser F_RDLCK (leitura), F_WRLCK (escrita) ou F_UNLCK.
*/
static int travar_pagina(FILE *f, int n, short tipo_trava) {
    struct flock trava;
    memset(&trava, 0, sizeof(trava));
    trava.l_type   = tipo_trava;
    trava.l_whence = SEEK_SET;
    trava.l_start  = (long)n * TAMANHO_PAGINA;
    trava.l_len    = TAMANHO_PAGINA;

    if (fcntl(fileno(f), F_SETLKW, &trava) == -1) {
        fprintf(stderr, "Erro: falha ao travar a pagina %d\n", n);
        return -1;
    }
    return 0;
}

int total_paginas_alocadas(void) {
    return (int)(tamanho_arquivo() / TAMANHO_PAGINA);
}

/* Aloca uma nova pagina no fim do arquivo e retorna o numero da pagina recem criada (ou -1 em caso de erro) */
int alocar_pagina(void) {
    int nova_pagina = total_paginas_alocadas();
    unsigned char pagina_vazia[TAMANHO_PAGINA];
    memset(pagina_vazia, 0, TAMANHO_PAGINA);

    if (escrever_pagina_buffer(nova_pagina, pagina_vazia) != 0) {
        return -1;
    }
    return nova_pagina;
}

/*
 Lê 4KB da página n do arquivo e para dentro do buffer.
 Valida o numero da pagina (caso exista) e o tamanho do buffer recebido (deve ser exatamente 4KB).
 Retorna 0 em caso de sucesso,ou -1 em caso de erro.*/
int ler_pagina(int n, unsigned char *buffer, size_t tamanho_buffer) {
    if (buffer == NULL || tamanho_buffer != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: buffer invalido (deve ter exatamente %d bytes)\n", TAMANHO_PAGINA);
        return -1;
    }
    if (n < 0 || n >= total_paginas_alocadas()) {
        fprintf(stderr, "Erro: numero de pagina invalido (%d). Paginas alocadas: %d\n",
                n, total_paginas_alocadas());
        return -1;
    }

    FILE *f = fopen(ARQUIVO_DB, "rb");
    if (f == NULL) {
        fprintf(stderr, "Erro: nao foi possivel abrir '%s'\n", ARQUIVO_DB);
        return -1;
    }

    if (travar_pagina(f, n, F_RDLCK) != 0) {
        fclose(f);
        return -1;
    }

    fseek(f, (long)n * TAMANHO_PAGINA, SEEK_SET);
    if (fread(buffer, 1, TAMANHO_PAGINA, f) != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: falha ao ler a pagina %d\n", n);
        travar_pagina(f, n, F_UNLCK);
        fclose(f);
        return -1;
    }

    travar_pagina(f, n, F_UNLCK);
    fclose(f);
    contador_leituras_disco++;
    return 0;
}

/* 
  Escreve 4KB de buffer na posicao da pagina n do arquivo.
  A escrita fica delimitada ao intervalo exato de bytes da pagina n
  possuindo o mesmo offset de inicio, e o mesmo tamanho fixo de TAMANHO_PAGINA.
  É protegida por uma trava (F_WRLCK) restrita a esse mesmo intervalo,
  garantindo que os bytes de outras paginas nunca sejam tocados.
  É usada por escrever_pagina() e alocar_pagina() */
static int escrever_pagina_buffer(int n, const unsigned char *buffer) {
    FILE *f = fopen(ARQUIVO_DB, "r+b");
    if (f == NULL) {
        f = fopen(ARQUIVO_DB, "w+b");
        if (f == NULL) {
            fprintf(stderr, "Erro: nao foi possivel abrir/criar '%s'\n", ARQUIVO_DB);
            return -1;
        }
    }

    if (travar_pagina(f, n, F_WRLCK) != 0) {
        fclose(f);
        return -1;
    }

    fseek(f, (long)n * TAMANHO_PAGINA, SEEK_SET);
    if (fwrite(buffer, 1, TAMANHO_PAGINA, f) != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: falha ao escrever a pagina %d\n", n);
        travar_pagina(f, n, F_UNLCK);
        fclose(f);
        return -1;
    }

    fflush(f);
    fsync(fileno(f));

    travar_pagina(f, n, F_UNLCK);
    fclose(f);
    return 0;
}

/*
  Escreve os 4KB de buffer na página n do arquivo,a qual precisa ter sido alocada previamente.
  Tambem valida o numero da pagina e o tamanho do buffer recebido.
  Retorna 0 em caso de sucesso,ou -1 em caso de erro.*/
int escrever_pagina(int n, unsigned char *buffer, size_t tamanho_buffer) {
    if (buffer == NULL || tamanho_buffer != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: buffer invalido (deve ter exatamente %d bytes)\n", TAMANHO_PAGINA);
        return -1;
    }
    if (n < 0 || n >= total_paginas_alocadas()) {
        fprintf(stderr, "Erro: pagina %d nao foi alocada. Use alocar_pagina() antes de escrever.\n", n);
        return -1;
    }

    return escrever_pagina_buffer(n, buffer);
}

/*
  Garante que os dados mantenham-se persistidos.
  Retorna 0 em caso de sucesso,ou -1 em caso de erro */
  int sincronizar_dados(void) {
    FILE *f = fopen(ARQUIVO_DB, "r+b");
    if (f == NULL) {
        fprintf(stderr, "Erro: nao foi possivel abrir '%s' para sincronizar\n", ARQUIVO_DB);
        return -1;
    }
    fflush(f);
    if (fsync(fileno(f)) != 0) {
        fprintf(stderr, "Erro: falha ao sincronizar dados com o disco\n");
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

/* Escreve um uint32_t em 4 bytes, sempre em little-endian, byte a byte.
 * Nao depende do endianness nativo da CPU (nao usa memcpy nem union). */
static void serializar_uint32_little_endian(uint32_t valor, unsigned char *destino) {
    destino[0] = (unsigned char)(valor & 0xFF);
    destino[1] = (unsigned char)((valor >> 8) & 0xFF);
    destino[2] = (unsigned char)((valor >> 16) & 0xFF);
    destino[3] = (unsigned char)((valor >> 24) & 0xFF);
}

/* Le 4 bytes em little-endian e reconstroi o uint32_t original. */
static uint32_t desserializar_uint32_little_endian(const unsigned char *origem) {
    return   (uint32_t)origem[0]
           | ((uint32_t)origem[1] << 8)
           | ((uint32_t)origem[2] << 16)
           | ((uint32_t)origem[3] << 24);
}

void serializar_registro(const Registro *registro, unsigned char *buffer) {
    serializar_uint32_little_endian((uint32_t)registro->id, buffer);
    serializar_uint32_little_endian((uint32_t)registro->valor, buffer + 4);
    size_t n = strnlen(registro->texto, TAM_CHAR);
    memcpy(buffer + 8, registro->texto, n);
    memset(buffer + 8 + n, 0, TAM_CHAR - n);
}

void desserializar_registro(const unsigned char *buffer, Registro *registro) {
    registro->id    = (int32_t)desserializar_uint32_little_endian(buffer);
    registro->valor = (int32_t)desserializar_uint32_little_endian(buffer + 4);
    memcpy(registro->texto, buffer + 8, TAM_CHAR);
    registro->texto[TAM_CHAR] = '\0';
}

#ifdef PAGE_MAIN // Compilar com -DPAGE_MAIN 

/*
 * Executa o ciclo completo de persistencia e leitura de um registro em disco:
 * serializa 'entrada' apos o cabecalho da pagina alvo, grava e sincroniza a
 * pagina, le a pagina de volta do disco, desserializa o registro lido,
 * exibe a pagina, o id, o valor e o total de leituras em disco, e retorna
 * a struct Registro desserializada (ou { .id = -1, .valor = 0 } em caso de falha).
 */
static Registro executar_fluxo_registro(int pagina_alvo, Registro entrada) {
    Registro saida = { .id = -1, .valor = 0 };
    unsigned char pagina_escrita[TAMANHO_PAGINA];
    unsigned char pagina_lida[TAMANHO_PAGINA];

    memset(pagina_escrita, 0, TAMANHO_PAGINA);
    memset(pagina_lida, 0, TAMANHO_PAGINA);

    serializar_registro(&entrada, pagina_escrita + TAMANHO_CABECALHO);

    if (escrever_pagina(pagina_alvo, pagina_escrita, TAMANHO_PAGINA) != 0) {
        return saida;
    }

    if (sincronizar_dados() != 0) {
        return saida;
    }

    if (ler_pagina(pagina_alvo, pagina_lida, TAMANHO_PAGINA) != 0) {
        return saida;
    }

    desserializar_registro(pagina_lida + TAMANHO_CABECALHO, &saida);

    printf("Pagina lida: %d | ID: %d | Valor: %d | Leituras no disco: %ld\n",
           pagina_alvo, saida.id, saida.valor, contador_leituras_disco);

    return saida;
}

int main(void) {
    const char *arquivo_teste = "test_page.dat";

    /* Remove arquivo de teste anterior, se existir */
    remove(arquivo_teste);

    if (configurar_arquivo(arquivo_teste) != 0) {
        return EXIT_FAILURE;
    }

    int p0 = alocar_pagina();
    if (p0 < 0) {
        return EXIT_FAILURE;
    }

    Registro r_in = { .id = 1, .valor = 20260001 };
    Registro r_out = executar_fluxo_registro(p0, r_in);

    /* Limpa o arquivo temporario de teste */
    remove(arquivo_teste);

    return (r_out.id == r_in.id && r_out.valor == r_in.valor)
           ? EXIT_SUCCESS
           : EXIT_FAILURE;
}
#endif // PAGE_MAIN 

#endif // PAGE 