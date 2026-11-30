/* ============================================================
 *                 MAIN (SHELL / DRIVER DO BANCO)
 * ============================================================
 * Uso:
 *   craft-db [-d DIR] [-i] [-q] [arquivo.sql ...]
 *
 * Compilacao:
 *   gcc -Wall -Wextra -DREADLINE main.c -o craft-db -lreadline
 *   (opcional: -DNUM_FRAMES=16 para variar a capacidade do cache)
 */

#include <time.h>
#include <sys/stat.h>

#include "../modules/storage/page.c"
#include "../modules/storage/cache.c"
#include "../modules/index/b_plus_tree.c"
#include "../modules/parser/tokenizer.c"
#include "../modules/parser/parser.c"
#include "../modules/catalog/catalog.c"
#include "../modules/executor/row/row.c"
#include "../modules/executor/validator/query_validator.c"
#include "../modules/executor/evaluator/expression_evaluator.c"
#include "../modules/executor/evaluator/predicate_evaluator.c"
#include "../modules/executor/result/query_result.c"                                                   
#include "../modules/executor/scan/table_scan.c"
#include "../modules/executor/scan/index_scan.c"
#include "../modules/executor/plan/execution_plan.c"

#ifdef READLINE
#include <stdio.h>
#include <readline/readline.h>
#include <readline/history.h>
#endif

/* ------------------------------------------------------------------ */
/* Constantes e estado da sessao                                       */
/* ------------------------------------------------------------------ */

#define CLI_PROMPT        "craft> "
#define CLI_PROMPT_CONT   "   ...> "
#define CLI_PROFUNDIDADE_MAX 8

#define CLI_OK    0
#define CLI_SAIR  1

typedef struct {
    Catalogo *cat;

    int  mostrar_plano;     /* .plan on/off                                    */
    int  eco;               /* repete o comando lido (scripts / stdin pipe)    */
    int  profundidade;      /* aninhamento de .read                            */

    /* contadores da sessao */
    long   comandos_sql;
    long   creates, indices_criados, inserts, selects;
    long   linhas_retornadas;
    long   erros;
    double tempo_select_ms;

    /* ultimo SELECT executado */
    int           tem_ultimo;
    char          ult_tabela[MAX_LEXEMA];
    MetodoAcesso  ult_metodo;
    MotivoEscolha ult_motivo;
    int           ult_degradado;
    long          ult_lidas, ult_descartadas, ult_emitidas;
    long          ult_acertos, ult_faltas, ult_leituras_disco;
    double        ult_ms;
} Sessao;

/* ------------------------------------------------------------------ */
/* Utilitarios                                                         */
/* ------------------------------------------------------------------ */

static double cli_agora_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* Imprime "Erro (fase): mensagem" em stderr e devolve -1. */
static int cli_erro(Sessao *s, const char *fase, const char *formato, ...)
{
    va_list ap;

    fflush(stdout);
    fprintf(stderr, "Erro (%s): ", fase);
    va_start(ap, formato);
    vfprintf(stderr, formato, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
    s->erros++;
    return -1;
}

static int cli_arquivo_existe(const char *caminho)
{
    FILE *f = fopen(caminho, "rb");
    if (f == NULL)
        return 0;
    fclose(f);
    return 1;
}

static void cli_aparar(char *texto)
{
    size_t n = strlen(texto);
    while (n > 0 && isspace((unsigned char)texto[n - 1]))
        texto[--n] = '\0';
}

static void cli_eco(const char *texto)
{
    int espaco = 0;

    printf("%s", CLI_PROMPT);
    for (const char *p = texto; *p; p++) {
        if (isspace((unsigned char)*p)) {
            espaco = 1;
        } else {
            if (espaco)
                putchar(' ');
            espaco = 0;
            putchar(*p);
        }
    }
    putchar('\n');
}

static int cli_salvar_catalogo(Sessao *s)
{
    if (!catalogo_salvar(s->cat, ARQUIVO_CATALOGO))
        return cli_erro(s, "catalogo", "nao foi possivel gravar '%s'", ARQUIVO_CATALOGO);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Abertura e encerramento do banco                                    */
/* ------------------------------------------------------------------ */

/*
 Inicia o cache, carrega o catalogo (criando-o se nao existir) e reabre a B+
 de cada tabela e de cada indice, criando os arquivos de dados ausentes.
 Retorna 0, ou -1 se o catalogo for invalido/nao puder ser criado.
 Problemas em uma tabela/indice isolado viram avisos.
*/
static int cli_abrir_banco(Sessao *s, int mostrar_resumo)
{
    Catalogo *cat = s->cat;
    int r, criados = 0, problemas = 0;

    inicializar_cache();

    r = catalogo_carregar(cat, ARQUIVO_CATALOGO);
    if (r < 0) {
        fprintf(stderr, "Erro: catalogo '%s' invalido: %s\n", ARQUIVO_CATALOGO, cat->mensagem);
        return -1;
    }
    if (r == 0 && !catalogo_salvar(cat, ARQUIVO_CATALOGO)) {
        fprintf(stderr, "Erro: nao foi possivel criar '%s'\n", ARQUIVO_CATALOGO);
        return -1;
    }

    for (int i = 0; i < cat->numero_tabelas; i++) {
        const TabelaCat *t = &cat->tabelas[i];
        int existia = cli_arquivo_existe(t->arquivo);
        BPlusCapacidades cap;

        if (!selecionar_arquivo_tabela(cat, t) ||
            descarregar_todo_cache() != 0 || sincronizar_dados() != 0) {
            fprintf(stderr, "Aviso: tabela '%s' indisponivel (%s)\n", t->nome,
                    cat->mensagem[0] ? cat->mensagem : "falha ao abrir/criar o arquivo");
            problemas++;
            continue;
        }
        if (bplus_verificar_operacoes(&cap) != 0) {
            fprintf(stderr, "Aviso: arvore B+ de '%s' (%s) parece corrompida\n", t->nome, t->arquivo);
            problemas++;
        }
        if (!existia)
            criados++;
    }

    for (int i = 0; i < cat->numero_indices; i++) {
        const IndiceCat *x = &cat->indices[i];
        int existia = cli_arquivo_existe(x->arquivo);

        if (reiniciar_cache() != 0 || configurar_arquivo(x->arquivo) != 0 ||
            inicializar_arvore() != 0 ||
            descarregar_todo_cache() != 0 || sincronizar_dados() != 0) {
            fprintf(stderr, "Aviso: indice '%s' indisponivel (arquivo %s)\n", x->nome, x->arquivo);
            problemas++;
            continue;
        }
        if (!existia)
            criados++;
    }

    if (mostrar_resumo) {
        printf("Banco aberto: %d tabela(s), %d indice(s)%s.\n",
               cat->numero_tabelas, cat->numero_indices,
               r == 0 ? " (catalogo novo criado)" : "");
        if (criados > 0)
            printf("%d arquivo(s) de dados criado(s).\n", criados);
        if (problemas > 0)
            printf("%d aviso(s) na abertura; veja as mensagens acima.\n", problemas);
        imprimir_estatisticas_cache();
    }
    return 0;
}

static void cli_encerrar_banco(Sessao *s)
{
    if (descarregar_todo_cache() != 0)
        fprintf(stderr, "Aviso: falha ao gravar paginas sujas no encerramento\n");
    sincronizar_dados();
    if (!catalogo_salvar(s->cat, ARQUIVO_CATALOGO))
        fprintf(stderr, "Aviso: nao foi possivel gravar '%s'\n", ARQUIVO_CATALOGO);
}

/* ------------------------------------------------------------------ */
/* Renderizacao do QueryResult em tabela                               */
/* ------------------------------------------------------------------ */

static void cli_celula(const QueryResult *qr, int linha, int coluna, char *buf, size_t tam)
{
    const ValorResultado *v = &qr->linhas[linha].valores[coluna];

    if (qr->colunas[coluna].tipo == TOKEN_INT)
        snprintf(buf, tam, "%d", (int)v->inteiro);
    else
        snprintf(buf, tam, "%s", v->texto);
}

static void cli_borda(const int *larg, int n)
{
    putchar('+');
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < larg[i] + 2; k++)
            putchar('-');
        putchar('+');
    }
    putchar('\n');
}

static void cli_renderizar(const QueryResult *qr)
{
    int  n = qr->numero_colunas;
    int  larg[MAX_COLUNAS] = {0};
    char celula[MAX_LEXEMA + 16];

    for (int c = 0; c < n; c++) {
        larg[c] = (int)strlen(qr->colunas[c].nome);
        for (int l = 0; l < qr->numero_linhas; l++) {
            int w;
            cli_celula(qr, l, c, celula, sizeof celula);
            w = (int)strlen(celula);
            if (w > larg[c])
                larg[c] = w;
        }
    }

    cli_borda(larg, n);
    putchar('|');
    for (int c = 0; c < n; c++) {
        if (qr->colunas[c].tipo == TOKEN_INT)
            printf(" %*s |", larg[c], qr->colunas[c].nome);
        else
            printf(" %-*s |", larg[c], qr->colunas[c].nome);
    }
    putchar('\n');
    cli_borda(larg, n);

    for (int l = 0; l < qr->numero_linhas; l++) {
        putchar('|');
        for (int c = 0; c < n; c++) {
            cli_celula(qr, l, c, celula, sizeof celula);
            if (qr->colunas[c].tipo == TOKEN_INT)
                printf(" %*s |", larg[c], celula);
            else
                printf(" %-*s |", larg[c], celula);
        }
        putchar('\n');
    }
    if (qr->numero_linhas > 0)
        cli_borda(larg, n);
}

/* ------------------------------------------------------------------ */
/* Pipeline do SELECT                                                  */
/*   validar -> planejar -> abrir cursor -> next/projetar -> resultado  */
/*   -> fechar -> renderizar                                           */
/* ------------------------------------------------------------------ */

static int cli_select(Sessao *s, const Comando *cmd, int apenas_plano)
{
    Validador        val;
    ConsultaValidada v;
    PlanoExecucao    plano;
    CursorPlano      cur;
    QueryResult      qr;
    Row              row;
    const char      *nomes[MAX_COLUNAS];
    int              r, falha_resultado = 0, rc_fechar;
    double           t0 = cli_agora_ms(), ms;
    long             leituras0 = (long)contador_leituras_disco;

    /* 1) validacao semantica */
    if (!validar_consulta(&val, s->cat, cmd, &v))
        return cli_erro(s, "validacao", "%s", val.mensagem);

    /* 2) plano de execucao */
    if (plano_criar(&plano, s->cat, cmd) != 0)
        return cli_erro(s, "planejamento", "%s", plano.mensagem);
    if (apenas_plano || s->mostrar_plano)
        plano_imprimir(&plano);
    if (apenas_plano)
        return 0;

    /* 3) resultado com metadados das colunas (SELECT *) */
       for (int i = 0; i < cmd->numero_projecao; i++)
        nomes[i] = cmd->projecao[i];
    if (qr_iniciar(&qr, v.tabela, cmd->numero_projecao > 0 ? nomes : NULL,
                   cmd->numero_projecao) != 0)
        return cli_erro(s, "execucao", "memoria insuficiente ao iniciar o resultado");

    /* 4) cursor do operador escolhido */
    if (plano_abrir(&cur, s->cat, &plano) != 0) {
        cli_erro(s, "execucao", "%s", cur.mensagem[0] ? cur.mensagem : "falha ao abrir o cursor");
        plano_fechar(&cur);
        qr_liberar(&qr);
        return -1;
    }

    /* 5) tuplas -> resultado */
    while ((r = plano_next(&cur, &row)) == 1) {
        if (qr_adicionar_row(&qr, &row) != 0) {
            falha_resultado = 1;
            break;
        }
    }

    /* 6) fecha SEMPRE (nenhum pin pendente) */
    rc_fechar = plano_fechar(&cur);
    ms = cli_agora_ms() - t0;

    if (r < 0 || falha_resultado) {
        cli_erro(s, "execucao", "%s",
                 falha_resultado ? "falha ao montar o resultado (memoria?)" : cur.mensagem);
        qr_liberar(&qr);
        return -1;
    }
    if (rc_fechar != 0) {
        cli_erro(s, "execucao", "falha ao fechar a varredura de '%s'", v.tabela->nome);
        qr_liberar(&qr);
        return -1;
    }
    if (s->mostrar_plano && cur.degradado)
        printf("  (Index Scan nao se aplicou: executado como Table Scan)\n");

    /* 7) estatisticas */
    s->selects++;
    s->linhas_retornadas += qr.numero_linhas;
    s->tempo_select_ms   += ms;
    s->tem_ultimo         = 1;
    snprintf(s->ult_tabela, sizeof s->ult_tabela, "%s", v.tabela->nome);
    s->ult_metodo         = cur.metodo;
    s->ult_motivo         = plano.motivo;
    s->ult_degradado      = cur.degradado;
    s->ult_lidas          = cur.linhas_lidas;
    s->ult_descartadas    = cur.linhas_descartadas;
    s->ult_emitidas       = cur.linhas_emitidas;
    s->ult_acertos        = cache.acertos;
    s->ult_faltas         = cache.faltas;
    s->ult_leituras_disco = (long)contador_leituras_disco - leituras0;
    s->ult_ms             = ms;

    /* 8) saida */
    cli_renderizar(&qr);
    printf("(%d linha(s), %.2f ms)\n", qr.numero_linhas, ms);
    qr_liberar(&qr);
    return 0;
}

/* ------------------------------------------------------------------ */
/* DDL / DML                                                           */
/* ------------------------------------------------------------------ */

static int cli_create_table(Sessao *s, const Comando *cmd, const ConsultaValidada *v)
{
    const char *arquivo = v->nova_tabela.arquivo;
    const TabelaCat *t;

    if (cli_arquivo_existe(arquivo))
        return cli_erro(s, "execucao",
                        "o arquivo '%s' ja existe mas nao pertence ao catalogo; "
                        "remova-o ou escolha outro nome de tabela", arquivo);

    if (!catalogo_executar(s->cat, cmd))
        return cli_erro(s, "execucao", "%s", s->cat->mensagem);

    if (cli_salvar_catalogo(s) != 0) {          /* desfaz: tabela so existiria em memoria */
        reiniciar_cache();
        remove(arquivo);
        s->cat->numero_tabelas--;
        return -1;
    }

    t = catalogo_buscar_tabela(s->cat, cmd->tabela);
    s->creates++;
    printf("Tabela '%s' criada (%d coluna(s), arquivo %s).\n",
           t ? t->nome : cmd->tabela, t ? t->numero_colunas : 0, arquivo);
    return 0;
}

static int cli_create_index(Sessao *s, const Comando *cmd)
{
    /* validar_consulta() nao conhece CREATE INDEX: as regras estao no catalogo */
    if (!catalogo_executar(s->cat, cmd))
        return cli_erro(s, "execucao", "%s", s->cat->mensagem);

    if (cli_salvar_catalogo(s) != 0) {
        desfazer_ultimo_indice(s->cat);
        return -1;
    }
    s->indices_criados++;
    printf("Indice '%s' criado em %s(%s).\n", cmd->indice, cmd->tabela, cmd->coluna_indice);
    printf("  (aviso: o planejador ainda so usa o indice primario; INSERT nao popula indices secundarios)\n");
    return 0;
}

static int cli_insert(Sessao *s, const Comando *cmd, const ConsultaValidada *v)
{
    if (!catalogo_executar(s->cat, cmd))
        return cli_erro(s, "execucao", "%s", s->cat->mensagem);
    s->inserts++;
    printf("1 linha inserida em '%s'.\n", v->tabela->nome);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Pipeline de um comando SQL                                          */
/*   texto -> tokenizer/parser -> validador -> execucao                */
/* ------------------------------------------------------------------ */

static int cli_despachar(Sessao *s, const Comando *cmd)
{
    Validador        val;
    ConsultaValidada v;

    if (cmd->tipo == CMD_CREATE_INDEX)
        return cli_create_index(s, cmd);

    if (cmd->tipo == CMD_SELECT)
        return cli_select(s, cmd, 0);

    if (!validar_consulta(&val, s->cat, cmd, &v))
        return cli_erro(s, "validacao", "%s", val.mensagem);

    switch (cmd->tipo) {
        case CMD_CREATE: return cli_create_table(s, cmd, &v);
        case CMD_INSERT: return cli_insert(s, cmd, &v);
        default:         return cli_erro(s, "execucao", "comando nao suportado");
    }
}

static int cli_executar_sql(Sessao *s, const char *texto)
{
    Parser  parser;
    Comando cmd;

    s->comandos_sql++;
    if (s->eco)
        cli_eco(texto);

    iniciar_parser(&parser, texto);
    if (!parse_comando(&parser, &cmd))
        return cli_erro(s, "sintaxe", "%s", parser.mensagem);
    return cli_despachar(s, &cmd);
}

/* ------------------------------------------------------------------ */
/* Comandos de controle (.tables, .schema, .plan, .stats, .exit ...)   */
/* ------------------------------------------------------------------ */

static void cli_ajuda(void)
{
    printf("Comandos de controle:\n"
           "  .tables              lista as tabelas e seus indices\n"
           "  .schema [tabela]     mostra o esquema (CREATE TABLE / CREATE INDEX)\n"
           "  .plan [on|off]       liga/desliga a exibicao do plano antes de cada SELECT\n"
           "  .plan SELECT ...;    mostra o plano sem executar a consulta\n"
           "  .stats               estatisticas de cache, disco e da sessao\n"
           "  .read arquivo.sql    executa os comandos de um arquivo\n"
           "  .help                esta ajuda\n"
           "  .exit | .quit        encerra (grava cache e catalogo)\n"
           "SQL: CREATE TABLE, CREATE INDEX, INSERT INTO ... VALUES, SELECT * FROM ... [WHERE ...];\n"
           "Comandos SQL terminam em ';' e podem ocupar varias linhas. '--' inicia comentario.\n");
}

static void cli_tables(const Sessao *s)
{
    const Catalogo *cat = s->cat;

    if (cat->numero_tabelas == 0) {
        printf("(nenhuma tabela)\n");
        return;
    }
    printf("  %-20s %-8s %-24s %s\n", "TABELA", "COLUNAS", "ARQUIVO", "INDICES");
    for (int i = 0; i < cat->numero_tabelas; i++) {
        const TabelaCat *t = &cat->tabelas[i];
        char lista[512];
        size_t uso = 0;

        lista[0] = '\0';
        for (int j = 0; j < cat->numero_indices; j++) {
            if (!contexto_igual(cat->indices[j].tabela, t->nome))
                continue;
            uso += (size_t)snprintf(lista + uso, sizeof lista - uso, "%s%s",
                                    uso ? ", " : "", cat->indices[j].nome);
            if (uso >= sizeof lista - 1)
                break;
        }
        printf("  %-20s %-8d %-24s %s\n", t->nome, t->numero_colunas, t->arquivo,
               lista[0] ? lista : "-");
    }
}

static void cli_schema_tabela(const Catalogo *cat, const TabelaCat *t)
{
    printf("CREATE TABLE %s (\n", t->nome);
    for (int j = 0; j < t->numero_colunas; j++) {
        const ColunaCat *c = &t->colunas[j];
        char linha[2 * MAX_LEXEMA];

        snprintf(linha, sizeof linha, "  %s %s%s", c->nome, nome_token(c->tipo),
                 j + 1 < t->numero_colunas ? "," : "");
        printf("%-34s-- bytes %d..%d\n", linha, c->deslocamento, c->deslocamento + c->tamanho - 1);
    }
    printf(");\n");

    for (int j = 0; j < cat->numero_indices; j++) {
        const IndiceCat *x = &cat->indices[j];
        if (contexto_igual(x->tabela, t->nome))
            printf("CREATE INDEX %s ON %s (%s);\n", x->nome, x->tabela, x->coluna);
    }
}

static void cli_schema(Sessao *s, const char *nome)
{
    const Catalogo *cat = s->cat;

    if (nome[0] != '\0') {
        const TabelaCat *t = catalogo_buscar_tabela(cat, nome);
        if (t == NULL)
            cli_erro(s, "schema", "tabela '%s' nao existe", nome);
        else
            cli_schema_tabela(cat, t);
        return;
    }
    if (cat->numero_tabelas == 0) {
        printf("(catalogo vazio)\n");
        return;
    }
    for (int i = 0; i < cat->numero_tabelas; i++) {
        if (i)
            putchar('\n');
        cli_schema_tabela(cat, &cat->tabelas[i]);
    }
}

static void cli_plano_de(Sessao *s, const char *sql)
{
    size_t  n = strlen(sql);
    char   *texto = malloc(n + 2);
    Parser  parser;
    Comando cmd;

    if (texto == NULL) {
        cli_erro(s, "plano", "memoria insuficiente");
        return;
    }
    memcpy(texto, sql, n + 1);
    if (n == 0 || texto[n - 1] != ';') {
        texto[n] = ';';
        texto[n + 1] = '\0';
    }

    iniciar_parser(&parser, texto);
    if (!parse_comando(&parser, &cmd))
        cli_erro(s, "sintaxe", "%s", parser.mensagem);
    else if (cmd.tipo != CMD_SELECT)
        cli_erro(s, "plano", ".plan so se aplica a SELECT");
    else
        cli_select(s, &cmd, 1);
    free(texto);
}

static void cli_stats(const Sessao *s)
{
    printf("Cache (desde o ultimo reinicio, feito a cada troca de tabela):\n  ");
    imprimir_estatisticas_cache();
    printf("  leituras fisicas de pagina (sessao): %ld\n", (long)contador_leituras_disco);

    printf("Sessao:\n"
           "  comandos SQL: %ld (CREATE TABLE: %ld, CREATE INDEX: %ld, INSERT: %ld, SELECT: %ld)\n"
           "  linhas retornadas: %ld | tempo em SELECT: %.2f ms | erros: %ld\n",
           s->comandos_sql, s->creates, s->indices_criados, s->inserts, s->selects,
           s->linhas_retornadas, s->tempo_select_ms, s->erros);

    if (!s->tem_ultimo) {
        printf("Ultimo SELECT: (nenhum)\n");
        return;
    }
    printf("Ultimo SELECT em '%s':\n"
           "  metodo: %s%s\n"
           "  motivo do plano: %s\n"
           "  linhas lidas: %ld | descartadas pelo WHERE: %ld | emitidas: %ld\n"
           "  cache: acertos=%ld faltas=%ld | leituras de disco: %ld\n"
           "  tempo: %.2f ms\n",
           s->ult_tabela,
           s->ult_metodo == ACESSO_INDEX_SCAN ? "Index Scan" : "Table Scan",
           s->ult_degradado ? " (degradado)" : "",
           plano_texto_motivo(s->ult_motivo),
           s->ult_lidas, s->ult_descartadas, s->ult_emitidas,
           s->ult_acertos, s->ult_faltas, s->ult_leituras_disco, s->ult_ms);
}

/* ------------------------------------------------------------------ */
/* Leitura linha a linha                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    char  *buf;
    size_t tam, cap;
    int    em_string;     /* dentro de um literal 'texto' */
} Acumulador;

static int acc_add(Acumulador *a, char c)
{
    if (a->tam + 2 > a->cap) {
        size_t nova = a->cap ? a->cap * 2 : 256;
        char *p = realloc(a->buf, nova);
        if (p == NULL)
            return -1;
        a->buf = p;
        a->cap = nova;
    }
    a->buf[a->tam++] = c;
    a->buf[a->tam] = '\0';
    return 0;
}

static void acc_limpar(Acumulador *a)
{
    a->tam = 0;
    a->em_string = 0;
    if (a->buf)
        a->buf[0] = '\0';
}

static int cli_executar_fluxo(Sessao *s, FILE *f, const char *origem, int prompt, int eco);

static int cli_ler_arquivo(Sessao *s, const char *caminho)
{
    FILE *f;
    int   r;

    if (s->profundidade >= CLI_PROFUNDIDADE_MAX)
        return cli_erro(s, "read", "aninhamento de .read excede %d niveis", CLI_PROFUNDIDADE_MAX);
    f = fopen(caminho, "r");
    if (f == NULL)
        return cli_erro(s, "read", "nao foi possivel abrir '%s': %s", caminho, strerror(errno));
    s->profundidade++;
    r = cli_executar_fluxo(s, f, caminho, 0, 1);
    s->profundidade--;
    fclose(f);
    return r;
}

/* Executa um comando de controle (linha comeca em '.'). Devolve CLI_SAIR para .exit. */
static int cli_comando_shell(Sessao *s, const char *linha_original)
{
    char *linha = strdup(linha_original);
    char *cmd, *arg;
    int   resultado = CLI_OK;

    if (linha == NULL) {
        cli_erro(s, "shell", "memoria insuficiente");
        return CLI_OK;
    }
    cli_aparar(linha);
    cmd = linha;
    while (isspace((unsigned char)*cmd))
        cmd++;
    arg = cmd;
    while (*arg && !isspace((unsigned char)*arg))
        arg++;
    if (*arg) {
        *arg++ = '\0';
        while (isspace((unsigned char)*arg))
            arg++;
    }

    if (s->eco)
        printf("%s%s%s%s\n", CLI_PROMPT, cmd, *arg ? " " : "", arg);

    if (contexto_igual(cmd, ".exit") || contexto_igual(cmd, ".quit")) {
        resultado = CLI_SAIR;
    } else if (contexto_igual(cmd, ".help")) {
        cli_ajuda();
    } else if (contexto_igual(cmd, ".tables")) {
        cli_tables(s);
    } else if (contexto_igual(cmd, ".schema")) {
        cli_schema(s, arg);
    } else if (contexto_igual(cmd, ".stats")) {
        cli_stats(s);
    } else if (contexto_igual(cmd, ".plan")) {
        if (*arg == '\0')
            printf("Exibicao do plano: %s (use .plan on|off ou .plan SELECT ...;)\n",
                   s->mostrar_plano ? "ligada" : "desligada");
        else if (contexto_igual(arg, "on"))
            { s->mostrar_plano = 1; printf("Exibicao do plano: ligada\n"); }
        else if (contexto_igual(arg, "off"))
            { s->mostrar_plano = 0; printf("Exibicao do plano: desligada\n"); }
        else
            cli_plano_de(s, arg);
    } else if (contexto_igual(cmd, ".read")) {
        if (*arg == '\0')
            cli_erro(s, "read", "uso: .read arquivo.sql");
        else
            resultado = cli_ler_arquivo(s, arg);
    } else {
        cli_erro(s, "shell", "comando desconhecido '%s' (use .help)", cmd);
    }

    free(linha);
    return resultado;
}

/* Processa uma linha: comando de controle ou texto SQL (acumulado ate o ';'). */
static int cli_processar_linha(Sessao *s, Acumulador *a, const char *linha)
{
    const char *p = linha;

    if (a->tam == 0) {
        while (*p && isspace((unsigned char)*p))
            p++;
        if (*p == '.')
            return cli_comando_shell(s, p);
    }

    for (; *p; p++) {
        char c = *p;

        if (!a->em_string && c == '-' && p[1] == '-')
            break;                                  /* comentario ate o fim da linha */
        if (a->tam == 0 && isspace((unsigned char)c))
            continue;                               /* ignora espacos iniciais */
        if (c == '\n')
            a->em_string = 0;                       /* literal nao atravessa linhas */

        if (acc_add(a, c) != 0) {
            cli_erro(s, "leitura", "memoria insuficiente");
            acc_limpar(a);
            return CLI_OK;
        }
        if (c == '\'')
            a->em_string = !a->em_string;

        if (c == ';' && !a->em_string) {
            cli_executar_sql(s, a->buf);
            acc_limpar(a);
        }
    }
    return CLI_OK;
}

/* Le 'f' linha a linha. Devolve CLI_SAIR se .exit foi executado. */
static int cli_executar_fluxo(Sessao *s, FILE *f, const char *origem, int prompt, int eco)
{
    Acumulador a = { NULL, 0, 0, 0 };
    char  *linha = NULL;
    size_t cap = 0;
    int    resultado = CLI_OK, eco_anterior = s->eco, primeira_linha = 1;

    s->eco = eco;
    
    ssize_t n;

#ifdef READLINE
        for(;;) {
        if (prompt && f == stdin) {
            char  *lida = readline(a.tam ? CLI_PROMPT_CONT : CLI_PROMPT);
            size_t len;

            if (lida == NULL)                       /* Ctrl+D */
                break;
            if (*lida)
                add_history(lida);
            len = strlen(lida);
            free(linha);
            linha = malloc(len + 2);
            if (linha == NULL) {
                free(lida);
                break;
            }
            memcpy(linha, lida, len);
            linha[len]     = '\n';                  /* readline nao devolve o '\n' */
            linha[len + 1] = '\0';
            cap = len + 2;
            free(lida);
        } else
#endif
        {
            if (prompt) {
                fputs(a.tam ? CLI_PROMPT_CONT : CLI_PROMPT, stdout);
                fflush(stdout);
            }
            n = getline(&linha, &cap, f);
            if (n < 0)
                break;
        }
   
        if (primeira_linha) {                       /* ignora BOM UTF-8 (EF BB BF) */
            primeira_linha = 0;
            if ((unsigned char)linha[0] == 0xEF && (unsigned char)linha[1] == 0xBB &&
                (unsigned char)linha[2] == 0xBF)
                memmove(linha, linha + 3, strlen(linha + 3) + 1);
        }
        if (cli_processar_linha(s, &a, linha) == CLI_SAIR) {
            resultado = CLI_SAIR;
            break;
        }
    }
    if (prompt && resultado != CLI_SAIR)
        putchar('\n');

    if (resultado != CLI_SAIR && a.tam > 0) {
        int vazio = 1;
        for (size_t i = 0; i < a.tam; i++)
            if (!isspace((unsigned char)a.buf[i]))
                vazio = 0;
        if (!vazio)
            cli_erro(s, "sintaxe", "comando incompleto em %s (faltou ';')", origem);
    }

    s->eco = eco_anterior;
    free(linha);
    free(a.buf);
    return resultado;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

static void cli_uso(const char *programa)
{
    fprintf(stderr,
            "uso: %s [opcoes] [arquivo.sql ...]\n"
            "  -d DIR   diretorio de dados (criado se nao existir; padrao: atual)\n"
            "  -i       continua em modo interativo apos executar os arquivos\n"
            "  -q       nao repete (eco) os comandos lidos de arquivos/pipe\n"
            "  -h       esta ajuda\n"
            "Sem arquivos, le comandos da entrada padrao.\n", programa);
}

int main(int argc, char **argv)
{
    static Catalogo cat;
    Sessao      s;
    const char *dir = NULL;
    int         interativo_apos = 0, quieto = 0, opt, sair = 0, terminal;
    int         nscripts;
    FILE      **scripts = NULL;

    memset(&s, 0, sizeof s);
    s.cat = &cat;

    while ((opt = getopt(argc, argv, "d:iqh")) != -1) {
        switch (opt) {
            case 'd': dir = optarg;        break;
            case 'i': interativo_apos = 1; break;
            case 'q': quieto = 1;          break;
            case 'h': cli_uso(argv[0]);    return 0;
            default:  cli_uso(argv[0]);    return 2;
        }
    }

    /* abre os scripts ANTES do chdir, para que caminhos relativos funcionem */
    nscripts = argc - optind;
    if (nscripts > 0) {
        scripts = calloc((size_t)nscripts, sizeof *scripts);
        if (scripts == NULL) {
            fprintf(stderr, "Erro: memoria insuficiente\n");
            return 2;
        }
        for (int i = 0; i < nscripts; i++) {
            scripts[i] = fopen(argv[optind + i], "r");
            if (scripts[i] == NULL) {
                fprintf(stderr, "Erro: nao foi possivel abrir '%s': %s\n",
                        argv[optind + i], strerror(errno));
                return 2;
            }
        }
    }

    if (dir != NULL && chdir(dir) != 0) {
        if (mkdir(dir, 0755) != 0 || chdir(dir) != 0) {
            fprintf(stderr, "Erro: diretorio de dados '%s' inacessivel: %s\n", dir, strerror(errno));
            return 2;
        }
    }

    terminal = isatty(STDIN_FILENO);
    if (cli_abrir_banco(&s, nscripts == 0 && terminal) != 0)
        return 2;

    for (int i = 0; i < nscripts && !sair; i++) {
        sair = cli_executar_fluxo(&s, scripts[i], argv[optind + i], 0, !quieto) == CLI_SAIR;
        fclose(scripts[i]);
    }

    if (!sair && (nscripts == 0 || interativo_apos)) {
        if (terminal)
            printf("CraftDB - digite .help para ajuda, .exit para sair.\n");
        cli_executar_fluxo(&s, stdin, "entrada padrao", terminal, !terminal && !quieto);
    }

    cli_encerrar_banco(&s);
    free(scripts);
    return (!terminal && s.erros > 0) ? 1 : 0;
}

