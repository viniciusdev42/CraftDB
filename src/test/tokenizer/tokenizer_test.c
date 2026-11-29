#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "../../modules/parser/tokenizer.c"

static int total_testes = 0;
static int testes_falhos = 0;

static void secao(const char *titulo)
{
    printf("\n--- %s ---\n", titulo);
}

#define CHECK(cond, mensagem) do { \
    total_testes++; \
    if ((cond)) { \
        printf("  [PASSOU] %s\n", (mensagem)); \
    } else { \
        testes_falhos++; \
        printf("  [FALHOU] %s\n", (mensagem)); \
        fprintf(stderr, "    -> condicao: (%s) | arquivo: %s:%d\n", \
                #cond, __FILE__, __LINE__); \
    } \
} while (0)

static void verificar_token(Tokenizador *t, TipoToken esperado,
                            const char *lexema, int linha, int coluna,
                            const char *descricao)
{
   Token token = proximo_token(t);
    char msg[320];

    int tipo_ok = (token.tipo == esperado);
    snprintf(msg, sizeof msg, "%s | tipo (esperado=%s, obtido=%s)",
             descricao, nome_token(esperado), nome_token(token.tipo));
    CHECK(tipo_ok, msg);

    int lexema_ok = (strcmp(token.lexema, lexema) == 0);
    snprintf(msg, sizeof msg, "%s | lexema (esperado=\"%s\", obtido=\"%s\")",
             descricao, lexema, token.lexema);
    CHECK(lexema_ok, msg);

    int pos_ok = (token.linha == linha && token.coluna == coluna);
    snprintf(msg, sizeof msg, "%s | posicao (esperado=%d:%d, obtido=%d:%d)",
             descricao, linha, coluna, token.linha, token.coluna);
    CHECK(pos_ok, msg);
}

/*
- Verifica a sequencia de tokens de uma entrada, ignorando TOKEN_ESPACO.
- Termina conferindo que o proximo token e TOKEN_FIM.
 */
static void verificar_sequencia(const char *sql,
                                const TipoToken *tipos,
                                const char *const *lexemas,
                                size_t quantidade,
                                const char *descricao)
{
    Tokenizador t;
    iniciar_tokenizador(&t, sql);
    char msg[320];

    for (size_t i = 0; i < quantidade; i++) {
        Token token = proximo_token(&t);
        while (token.tipo == TOKEN_ESPACO)
            token = proximo_token(&t);

        int tipo_ok = (token.tipo == tipos[i]);
        snprintf(msg, sizeof msg, "%s [idx %zu] | tipo (esperado=%s, obtido=%s)",
                 descricao, i, nome_token(tipos[i]), nome_token(token.tipo));
        CHECK(tipo_ok, msg);

        int lexema_ok = (strcmp(token.lexema, lexemas[i]) == 0);
        snprintf(msg, sizeof msg, "%s [idx %zu] | lexema (esperado=\"%s\", obtido=\"%s\")",
                 descricao, i, lexemas[i], token.lexema);
        CHECK(lexema_ok, msg);
    }

    Token fim = proximo_token(&t);
    while (fim.tipo == TOKEN_ESPACO)
        fim = proximo_token(&t);

    int fim_ok = (fim.tipo == TOKEN_FIM);
    snprintf(msg, sizeof msg, "%s | fim de entrada (esperado=TOKEN_FIM, obtido=%s)",
             descricao, nome_token(fim.tipo));
    CHECK(fim_ok, msg);
}

static void testar_inicializacao_e_fim(void)
{
    secao("Inicializacao e fim");
    Tokenizador t;
    iniciar_tokenizador(&t, "");
    CHECK(t.posicao == 0, "posicao inicial deve ser zero");
    CHECK(t.linha == 1, "linha inicial deve ser um");
    CHECK(t.coluna == 1, "coluna inicial deve ser um");
    verificar_token(&t, TOKEN_FIM, "", 1, 1, "entrada vazia deve produzir FIM");
    verificar_token(&t, TOKEN_FIM, "", 1, 1, "FIM repetido permanece no fim");
}

static void testar_palavras_reservadas(void)
{
    secao("Palavras reservadas");
    Tokenizador t;
    iniciar_tokenizador(&t, "CREATE TABLE INSERT INTO VALUES SELECT FROM WHERE AND INT CHAR");
    verificar_token(&t, TOKEN_CREATE, "CREATE", 1, 1, "CREATE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_TABLE, "TABLE", 1, 8, "TABLE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 13, "espaco");
    verificar_token(&t, TOKEN_INSERT, "INSERT", 1, 14, "INSERT");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 20, "espaco");
    verificar_token(&t, TOKEN_INTO, "INTO", 1, 21, "INTO");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 25, "espaco");
    verificar_token(&t, TOKEN_VALUES, "VALUES", 1, 26, "VALUES");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 32, "espaco");
    verificar_token(&t, TOKEN_SELECT, "SELECT", 1, 33, "SELECT");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 39, "espaco");
    verificar_token(&t, TOKEN_FROM, "FROM", 1, 40, "FROM");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 44, "espaco");
    verificar_token(&t, TOKEN_WHERE, "WHERE", 1, 45, "WHERE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 50, "espaco");
    verificar_token(&t, TOKEN_AND, "AND", 1, 51, "AND");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 54, "espaco");
    verificar_token(&t, TOKEN_INT, "INT", 1, 55, "INT");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 58, "espaco");
    verificar_token(&t, TOKEN_CHAR, "CHAR", 1, 59, "CHAR");
    verificar_token(&t, TOKEN_FIM, "", 1, 63, "fim apos palavras reservadas");
}

static void testar_palavras_case_insensitive(void)
{
    secao("Palavras case-insensitive");
    Tokenizador t;
    iniciar_tokenizador(&t, "select Select sElEcT");
    verificar_token(&t, TOKEN_SELECT, "select", 1, 1, "select minusculo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_SELECT, "Select", 1, 8, "Select misto");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 14, "espaco");
    verificar_token(&t, TOKEN_SELECT, "sElEcT", 1, 15, "SELECT misto");
}

static void testar_identificadores(void)
{
    secao("Identificadores");
    Tokenizador t;
    iniciar_tokenizador(&t, "alunos _id aluno123 A1 _");
    verificar_token(&t, TOKEN_IDENTACAO, "alunos", 1, 1, "identificador simples");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "_id", 1, 8, "identificador iniciado por sublinhado");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 11, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "aluno123", 1, 12, "identificador com digitos");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 20, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "A1", 1, 21, "identificador alfanumerico");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 23, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "_", 1, 24, "identificador sublinhado");
}

static void testar_simbolos(void)
{
    secao("Simbolos");
    Tokenizador t;
    iniciar_tokenizador(&t, "(),;*=");
    verificar_token(&t, TOKEN_ABRE_PARENTESE, "(", 1, 1, "(");
    verificar_token(&t, TOKEN_FECHA_PARENTESE, ")", 1, 2, ")");
    verificar_token(&t, TOKEN_VIRGULA, ",", 1, 3, "virgula");
    verificar_token(&t, TOKEN_PONTO_VIRGULA, ";", 1, 4, "ponto e virgula");
    verificar_token(&t, TOKEN_ASTERISCO, "*", 1, 5, "asterisco");
    verificar_token(&t, TOKEN_IGUAL, "=", 1, 6, "igual");
}

static void testar_operadores(void)
{
    secao("Operadores");
    Tokenizador t;
    iniciar_tokenizador(&t, "< <= <> > >= != !");
    verificar_token(&t, TOKEN_MENOR, "<", 1, 1, "menor");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 2, "espaco");
    verificar_token(&t, TOKEN_MENOR_IGUAL, "<=", 1, 3, "menor ou igual");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 5, "espaco");
    verificar_token(&t, TOKEN_DIFERENTE, "<>", 1, 6, "diferente SQL");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 8, "espaco");
    verificar_token(&t, TOKEN_MAIOR, ">", 1, 9, "maior");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 10, "espaco");
    verificar_token(&t, TOKEN_MAIOR_IGUAL, ">=", 1, 11, "maior ou igual");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 13, "espaco");
    verificar_token(&t, TOKEN_DIFERENTE, "!=", 1, 14, "diferente alternativo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 16, "espaco");
    verificar_token(&t, TOKEN_ERRO, "!", 1, 17, "exclamacao isolada e erro");
}

static void testar_numeros(void)
{
    secao("Numeros");
    Tokenizador t;
    iniciar_tokenizador(&t, "0 123 999999");
    verificar_token(&t, TOKEN_NUMERO, "0", 1, 1, "zero");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 2, "espaco");
    verificar_token(&t, TOKEN_NUMERO, "123", 1, 3, "inteiro positivo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 6, "espaco");
    verificar_token(&t, TOKEN_NUMERO, "999999", 1, 7, "numero maior");
}

static void testar_strings(void)
{
     secao("Strings");

    /* O limite de CHAR e 60 caracteres; testa o limite e o primeiro excesso. */
    char string_60[TAM_CHAR + 1];
    char string_61[TAM_CHAR + 2];
    char entrada[256];

    memset(string_60, 'A', TAM_CHAR);
    string_60[TAM_CHAR] = '\0';
    memset(string_61, 'B', TAM_CHAR + 1);
    string_61[TAM_CHAR + 1] = '\0';

    snprintf(entrada, sizeof entrada, "'' 'Ana' '%s' '%s' 'sem fechamento",
             string_60, string_61);

    Tokenizador t;
    iniciar_tokenizador(&t, entrada);
    verificar_token(&t, TOKEN_STRING, "", 1, 1, "string vazia");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 3, "espaco");
    verificar_token(&t, TOKEN_STRING, "Ana", 1, 4, "string curta");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 9, "espaco");
    verificar_token(&t, TOKEN_STRING, string_60, 1, 10,
                     "string com TAM_CHAR caracteres deve ser aceita");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 10 + TAM_CHAR + 2, "espaco");
    verificar_token(&t, TOKEN_ERRO, string_61, 1, 10 + TAM_CHAR + 3,
                     "string com TAM_CHAR + 1 caracteres deve ser erro");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 10 + TAM_CHAR + 3 + (TAM_CHAR + 1) + 2,
                     "espaco");
    verificar_token(&t, TOKEN_ERRO, "sem fechamento", 1,
                     10 + TAM_CHAR + 3 + (TAM_CHAR + 1) + 3,
                     "string sem aspas de fechamento");
}

static void testar_espacos_e_posicoes(void)
{
    secao("Espacos e posicoes");
    Tokenizador t;
    iniciar_tokenizador(&t, "a \t \nb");
    verificar_token(&t, TOKEN_IDENTACAO, "a", 1, 1, "primeiro identificador");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 2, "sequencia de espacos em branco");
    verificar_token(&t, TOKEN_IDENTACAO, "b", 2, 1, "identificador apos quebra de linha");
}

static void testar_palavras_nao_suportadas(void)
{
    secao("Palavras nao suportadas");
    /* "ON" nao entra aqui: e palavra reservada suportada (CREATE INDEX ... ON) */
    Tokenizador t;
    iniciar_tokenizador(&t, "OR JOIN INNER LEFT RIGHT ORDER BY GROUP HAVING COUNT SUM AVG MIN MAX");
    const char *palavras[] = {
        "OR", "JOIN", "INNER", "LEFT", "RIGHT", "ORDER", "BY",
        "GROUP", "HAVING", "COUNT", "SUM", "AVG", "MIN", "MAX"
    };
    char msg[160];
    for (size_t i = 0; i < sizeof palavras / sizeof palavras[0]; i++) {
        Token token = proximo_token(&t);
        snprintf(msg, sizeof msg, "palavra '%s' marcada como TOKEN_NAO_SUPORTADO", palavras[i]);
        CHECK(token.tipo == TOKEN_NAO_SUPORTADO, msg);

        snprintf(msg, sizeof msg, "lexema esperado '%s' (obtido '%s')", palavras[i], token.lexema);
        CHECK(strcmp(token.lexema, palavras[i]) == 0, msg);

        if (i + 1 < sizeof palavras / sizeof palavras[0])
            (void)proximo_token(&t); /* token ESPACO */
    }
}

static void testar_entradas_invalidas(void)
{
    secao("Entradas invalidas");
    Tokenizador t;
    iniciar_tokenizador(&t, "@ 12abc abc$");
    verificar_token(&t, TOKEN_ERRO, "@", 1, 1, "caractere invalido");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 2, "espaco");
    verificar_token(&t, TOKEN_ERRO, "12abc", 1, 3, "numero colado em letras");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 8, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "abc", 1, 9, "identificador antes de caractere invalido");
    verificar_token(&t, TOKEN_ERRO, "$", 1, 12, "caractere invalido apos identificador");
}

static void testar_identificador_longo(void)
{
    secao("Identificador longo");
    char entrada[100];
    memset(entrada, 'a', 70);
    entrada[70] = '\0';

    Tokenizador t;
    iniciar_tokenizador(&t, entrada);
    Token token = proximo_token(&t);
    CHECK(token.tipo == TOKEN_ERRO, "identificador maior que MAX_LEXEMA deve ser erro");
    CHECK(strlen(token.lexema) == MAX_LEXEMA - 1, "lexema deve ser truncado ao limite do buffer");
}

static void testar_comando_completo(void)
{
    secao("Comando SELECT completo");
    const char *sql =
        "SELECT * FROM alunos WHERE id >= 1 AND nome <> 'Bia';";
    Tokenizador t;
    iniciar_tokenizador(&t, sql);

    const TipoToken esperados[] = {
        TOKEN_SELECT, TOKEN_ESPACO, TOKEN_ASTERISCO, TOKEN_ESPACO,
        TOKEN_FROM, TOKEN_ESPACO, TOKEN_IDENTACAO, TOKEN_ESPACO,
        TOKEN_WHERE, TOKEN_ESPACO, TOKEN_IDENTACAO, TOKEN_ESPACO,
        TOKEN_MAIOR_IGUAL, TOKEN_ESPACO, TOKEN_NUMERO, TOKEN_ESPACO,
        TOKEN_AND, TOKEN_ESPACO, TOKEN_IDENTACAO, TOKEN_ESPACO,
        TOKEN_DIFERENTE, TOKEN_ESPACO, TOKEN_STRING, TOKEN_PONTO_VIRGULA,
        TOKEN_FIM
    };

    char msg[160];
    for (size_t i = 0; i < sizeof esperados / sizeof esperados[0]; i++) {
        Token token = proximo_token(&t);
        snprintf(msg, sizeof msg, "SELECT completo [token %zu]: esperado %s, obtido %s",
                 i, nome_token(esperados[i]), nome_token(token.tipo));
        CHECK(token.tipo == esperados[i], msg);
    }
}

/* ------------------------------------------------------------------ */
/* Testes de CREATE INDEX                                              */
/* ------------------------------------------------------------------ */

static void testar_palavras_index_on(void)
{
    secao("CREATE INDEX - Palavras INDEX e ON");
    Tokenizador t;
    iniciar_tokenizador(&t, "INDEX ON index on Index On iNdEx oN");
    verificar_token(&t, TOKEN_INDEX, "INDEX", 1, 1, "INDEX maiusculo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 6, "espaco");
    verificar_token(&t, TOKEN_ON, "ON", 1, 7, "ON maiusculo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 9, "espaco");
    verificar_token(&t, TOKEN_INDEX, "index", 1, 10, "index minusculo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 15, "espaco");
    verificar_token(&t, TOKEN_ON, "on", 1, 16, "on minusculo");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 18, "espaco");
    verificar_token(&t, TOKEN_INDEX, "Index", 1, 19, "Index misto");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 24, "espaco");
    verificar_token(&t, TOKEN_ON, "On", 1, 25, "On misto");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 27, "espaco");
    verificar_token(&t, TOKEN_INDEX, "iNdEx", 1, 28, "iNdEx misto");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 33, "espaco");
    verificar_token(&t, TOKEN_ON, "oN", 1, 34, "oN misto");
    verificar_token(&t, TOKEN_FIM, "", 1, 36, "fim apos INDEX/ON");
}

static void testar_index_on_nao_sao_nao_suportados(void)
{
    secao("CREATE INDEX - INDEX e ON nao sao NAO_SUPORTADO");
    Tokenizador t;
    iniciar_tokenizador(&t, "INDEX ON");
    Token token = proximo_token(&t);
    CHECK(token.tipo != TOKEN_NAO_SUPORTADO, "INDEX nao pode ser NAO_SUPORTADO");
    CHECK(token.tipo != TOKEN_IDENTACAO, "INDEX nao pode ser identificador");
    (void)proximo_token(&t); /* ESPACO */
    token = proximo_token(&t);
    CHECK(token.tipo != TOKEN_NAO_SUPORTADO, "ON nao pode ser NAO_SUPORTADO");
    CHECK(token.tipo != TOKEN_IDENTACAO, "ON nao pode ser identificador");
}

static void testar_prefixos_de_index_on_sao_identificadores(void)
{
    secao("CREATE INDEX - Prefixos de INDEX/ON sao identificadores");
    /* palavras que apenas comecam com INDEX/ON nao sao reservadas */
    Tokenizador t;
    iniciar_tokenizador(&t, "online index1 indexes _on on_x idx");
    verificar_token(&t, TOKEN_IDENTACAO, "online", 1, 1, "online e identificador");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "index1", 1, 8, "index1 e identificador");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 14, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "indexes", 1, 15, "indexes e identificador");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 22, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "_on", 1, 23, "_on e identificador");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 26, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "on_x", 1, 27, "on_x e identificador");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 31, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "idx", 1, 32, "idx e identificador");
}

static void testar_create_index_posicoes(void)
{
    secao("CREATE INDEX - Posicoes");
    Tokenizador t;
    iniciar_tokenizador(&t, "CREATE INDEX idx_nome ON alunos (nome);");
    verificar_token(&t, TOKEN_CREATE, "CREATE", 1, 1, "CREATE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_INDEX, "INDEX", 1, 8, "INDEX");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 13, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "idx_nome", 1, 14, "nome do indice");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 22, "espaco");
    verificar_token(&t, TOKEN_ON, "ON", 1, 23, "ON");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 25, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "alunos", 1, 26, "nome da tabela");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 32, "espaco");
    verificar_token(&t, TOKEN_ABRE_PARENTESE, "(", 1, 33, "abre parentese");
    verificar_token(&t, TOKEN_IDENTACAO, "nome", 1, 34, "nome da coluna");
    verificar_token(&t, TOKEN_FECHA_PARENTESE, ")", 1, 38, "fecha parentese");
    verificar_token(&t, TOKEN_PONTO_VIRGULA, ";", 1, 39, "ponto e virgula");
    verificar_token(&t, TOKEN_FIM, "", 1, 40, "fim do CREATE INDEX");
}

static void testar_create_index_case_insensitive(void)
{
    secao("CREATE INDEX - Case-insensitive");
    const TipoToken tipos[] = {
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_IDENTACAO, TOKEN_ON,
        TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_FECHA_PARENTESE, TOKEN_PONTO_VIRGULA
    };
    const char *const lexemas[] = {
        "create", "index", "idx", "on", "t", "(", "c", ")", ";"
    };
    verificar_sequencia("create index idx on t (c);", tipos, lexemas,
                        sizeof tipos / sizeof tipos[0],
                        "CREATE INDEX em minusculas");

    const char *const lexemas_mistos[] = {
        "Create", "iNdEx", "idx", "On", "t", "(", "c", ")", ";"
    };
    verificar_sequencia("Create iNdEx idx On t (c);", tipos, lexemas_mistos,
                        sizeof tipos / sizeof tipos[0],
                        "CREATE INDEX em caixa mista");
}

static void testar_create_index_sem_espacos_nos_parenteses(void)
{
    secao("CREATE INDEX - Sem espacos nos parenteses");
    const TipoToken tipos[] = {
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_IDENTACAO, TOKEN_ON,
        TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_FECHA_PARENTESE, TOKEN_PONTO_VIRGULA
    };
    const char *const lexemas[] = {
        "CREATE", "INDEX", "idx", "ON", "t", "(", "c", ")", ";"
    };
    verificar_sequencia("CREATE INDEX idx ON t(c);", tipos, lexemas,
                        sizeof tipos / sizeof tipos[0],
                        "parenteses colados no nome da tabela");
}

static void testar_create_index_varias_linhas(void)
{
    secao("CREATE INDEX - Varias linhas");
    Tokenizador t;
    iniciar_tokenizador(&t, "CREATE INDEX idx\nON alunos\n  (id);");
    verificar_token(&t, TOKEN_CREATE, "CREATE", 1, 1, "CREATE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_INDEX, "INDEX", 1, 8, "INDEX");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 13, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "idx", 1, 14, "nome do indice");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 17, "quebra de linha");
    verificar_token(&t, TOKEN_ON, "ON", 2, 1, "ON na segunda linha");
    verificar_token(&t, TOKEN_ESPACO, " ", 2, 3, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "alunos", 2, 4, "tabela na segunda linha");
    verificar_token(&t, TOKEN_ESPACO, " ", 2, 10, "quebra de linha e indentacao");
    verificar_token(&t, TOKEN_ABRE_PARENTESE, "(", 3, 3, "abre parentese na terceira linha");
    verificar_token(&t, TOKEN_IDENTACAO, "id", 3, 4, "coluna na terceira linha");
    verificar_token(&t, TOKEN_FECHA_PARENTESE, ")", 3, 6, "fecha parentese");
    verificar_token(&t, TOKEN_PONTO_VIRGULA, ";", 3, 7, "ponto e virgula");
    verificar_token(&t, TOKEN_FIM, "", 3, 8, "fim na terceira linha");
}

static void testar_create_index_varias_colunas(void)
{
    secao("CREATE INDEX - Varias colunas");
    /* o tokenizador aceita a lista; rejeitar mais de uma coluna e papel do parser */
    const TipoToken tipos[] = {
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_IDENTACAO, TOKEN_ON,
        TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_VIRGULA, TOKEN_IDENTACAO, TOKEN_FECHA_PARENTESE,
        TOKEN_PONTO_VIRGULA
    };
    const char *const lexemas[] = {
        "CREATE", "INDEX", "idx", "ON", "t", "(", "a", ",", "b", ")", ";"
    };
    verificar_sequencia("CREATE INDEX idx ON t (a, b);", tipos, lexemas,
                        sizeof tipos / sizeof tipos[0],
                        "CREATE INDEX com duas colunas");
}

static void testar_create_index_nome_reservado(void)
{
    secao("CREATE INDEX - Nome reservado");
    /* um nome de indice igual a palavra reservada nao vira IDENT */
    const TipoToken tipos[] = {
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_INDEX, TOKEN_ON,
        TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_FECHA_PARENTESE, TOKEN_PONTO_VIRGULA
    };
    const char *const lexemas[] = {
        "CREATE", "INDEX", "index", "ON", "t", "(", "c", ")", ";"
    };
    verificar_sequencia("CREATE INDEX index ON t (c);", tipos, lexemas,
                        sizeof tipos / sizeof tipos[0],
                        "nome de indice igual a palavra reservada");

    const TipoToken tipos_tabela[] = {
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_IDENTACAO, TOKEN_ON,
        TOKEN_ON, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_FECHA_PARENTESE, TOKEN_PONTO_VIRGULA
    };
    const char *const lexemas_tabela[] = {
        "CREATE", "INDEX", "idx", "ON", "on", "(", "c", ")", ";"
    };
    verificar_sequencia("CREATE INDEX idx ON on (c);", tipos_tabela, lexemas_tabela,
                        sizeof tipos_tabela / sizeof tipos_tabela[0],
                        "nome de tabela igual a palavra reservada");
}

static void testar_create_index_nomes_invalidos(void)
{
    secao("CREATE INDEX - Nomes invalidos");
    /* nome iniciado por digito */
    Tokenizador t;
    iniciar_tokenizador(&t, "CREATE INDEX 1idx ON t (c);");
    verificar_token(&t, TOKEN_CREATE, "CREATE", 1, 1, "CREATE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_INDEX, "INDEX", 1, 8, "INDEX");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 13, "espaco");
    verificar_token(&t, TOKEN_ERRO, "1idx", 1, 14, "nome de indice iniciado por digito");

    /* hifen no nome do indice: IDENT, ERRO, IDENT */
    iniciar_tokenizador(&t, "CREATE INDEX idx-nome ON t (c);");
    verificar_token(&t, TOKEN_CREATE, "CREATE", 1, 1, "CREATE");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 7, "espaco");
    verificar_token(&t, TOKEN_INDEX, "INDEX", 1, 8, "INDEX");
    verificar_token(&t, TOKEN_ESPACO, " ", 1, 13, "espaco");
    verificar_token(&t, TOKEN_IDENTACAO, "idx", 1, 14, "inicio do nome com hifen");
    verificar_token(&t, TOKEN_ERRO, "-", 1, 17, "hifen e caractere invalido");
    verificar_token(&t, TOKEN_IDENTACAO, "nome", 1, 18, "resto do nome apos hifen");

    /* ponto no nome (schema.tabela nao e suportado) */
    iniciar_tokenizador(&t, "CREATE INDEX idx ON db.t (c);");
    for (int i = 0; i < 7; i++)
        (void)proximo_token(&t); /* CREATE ' ' INDEX ' ' idx ' ' ON */
    (void)proximo_token(&t);     /* espaco */
    verificar_token(&t, TOKEN_IDENTACAO, "db", 1, 21, "prefixo antes do ponto");
    verificar_token(&t, TOKEN_ERRO, ".", 1, 23, "ponto e caractere invalido");
    verificar_token(&t, TOKEN_IDENTACAO, "t", 1, 24, "tabela apos o ponto");
}

static void testar_create_index_nome_longo(void)
{
    secao("CREATE INDEX - Nome longo");
    /* nome de indice com 70 caracteres estoura MAX_LEXEMA */
    char sql[200];
    char nome[71];
    memset(nome, 'i', 70);
    nome[70] = '\0';
    snprintf(sql, sizeof sql, "CREATE INDEX %s ON t (c);", nome);

    Tokenizador t;
    iniciar_tokenizador(&t, sql);
    (void)proximo_token(&t); /* CREATE */
    (void)proximo_token(&t); /* espaco */
    (void)proximo_token(&t); /* INDEX  */
    (void)proximo_token(&t); /* espaco */
    Token token = proximo_token(&t);
    CHECK(token.tipo == TOKEN_ERRO, "nome de indice maior que MAX_LEXEMA deve ser erro");
    CHECK(strlen(token.lexema) == MAX_LEXEMA - 1, "lexema do indice truncado ao limite");

    /* nome com exatamente MAX_LEXEMA - 1 caracteres e valido */
    char nome_limite[MAX_LEXEMA];
    memset(nome_limite, 'i', MAX_LEXEMA - 1);
    nome_limite[MAX_LEXEMA - 1] = '\0';
    snprintf(sql, sizeof sql, "CREATE INDEX %s ON t (c);", nome_limite);

    iniciar_tokenizador(&t, sql);
    (void)proximo_token(&t);
    (void)proximo_token(&t);
    (void)proximo_token(&t);
    (void)proximo_token(&t);
    token = proximo_token(&t);
    CHECK(token.tipo == TOKEN_IDENTACAO, "nome de indice no limite deve ser identificador");
    CHECK(strlen(token.lexema) == MAX_LEXEMA - 1, "lexema no limite preservado");
}

static void testar_create_index_nao_suportado(void)
{
    secao("CREATE INDEX - Palavra nao suportada");
    /* UNIQUE nao e reservada (vira IDENT); USING e ASC/DESC tambem; o parser decide.
- Aqui garantimos so que palavras fora do escopo continuam sinalizadas. */
    const TipoToken tipos[] = {
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_IDENTACAO, TOKEN_ON,
        TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_FECHA_PARENTESE, TOKEN_NAO_SUPORTADO, TOKEN_IDENTACAO,
        TOKEN_PONTO_VIRGULA
    };
    const char *const lexemas[] = {
        "CREATE", "INDEX", "idx", "ON", "t", "(", "c", ")", "ORDER", "x", ";"
    };
    verificar_sequencia("CREATE INDEX idx ON t (c) ORDER x;", tipos, lexemas,
                        sizeof tipos / sizeof tipos[0],
                        "palavra nao suportada apos CREATE INDEX");
}

static void testar_create_table_e_index_em_sequencia(void)
{
    secao("CREATE TABLE seguido de CREATE INDEX");
    const char *sql =
        "CREATE TABLE t (id INT, nome CHAR);\n"
        "CREATE INDEX idx ON t (id);";
    Tokenizador t;
    iniciar_tokenizador(&t, sql);

    const TipoToken esperados[] = {
        TOKEN_CREATE, TOKEN_TABLE, TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE,
        TOKEN_IDENTACAO, TOKEN_INT, TOKEN_VIRGULA, TOKEN_IDENTACAO,
        TOKEN_CHAR, TOKEN_FECHA_PARENTESE, TOKEN_PONTO_VIRGULA,
        TOKEN_CREATE, TOKEN_INDEX, TOKEN_IDENTACAO, TOKEN_ON,
        TOKEN_IDENTACAO, TOKEN_ABRE_PARENTESE, TOKEN_IDENTACAO,
        TOKEN_FECHA_PARENTESE, TOKEN_PONTO_VIRGULA, TOKEN_FIM
    };

    int linha_do_segundo_create = 0;
    int create_vistos = 0;
    char msg[160];
    for (size_t i = 0; i < sizeof esperados / sizeof esperados[0]; i++) {
        Token token = proximo_token(&t);
        while (token.tipo == TOKEN_ESPACO)
            token = proximo_token(&t);
        snprintf(msg, sizeof msg, "sequencia CREATE TABLE + INDEX [token %zu]: esperado %s, obtido %s",
                 i, nome_token(esperados[i]), nome_token(token.tipo));
        CHECK(token.tipo == esperados[i], msg);
        if (token.tipo == TOKEN_CREATE && ++create_vistos == 2)
            linha_do_segundo_create = token.linha;
    }
    CHECK(linha_do_segundo_create == 2, "segundo CREATE deve estar na linha 2");
}

static void imprimir_resumo(void)
{
    int testes_passados = total_testes - testes_falhos;
    printf("\n========================================\n");
    printf("RESUMO DOS TESTES — TOKENIZER\n");
    printf("========================================\n");
    printf("Operacoes executadas : %d\n", total_testes);
    printf("Operacoes aprovadas  : %d\n", testes_passados);
    printf("Operacoes com falha  : %d\n", testes_falhos);
    printf("----------------------------------------\n");
    printf("Status final         : %s\n", testes_falhos == 0 ? "SUCESSO" : "FRACASSO");
    printf("========================================\n");
}

int main(void)
{
    printf("Executando testes do tokenizador...\n");

    testar_inicializacao_e_fim();
    testar_palavras_reservadas();
    testar_palavras_case_insensitive();
    testar_identificadores();
    testar_simbolos();
    testar_operadores();
    testar_numeros();
    testar_strings();
    testar_espacos_e_posicoes();
    testar_palavras_nao_suportadas();
    testar_entradas_invalidas();
    testar_identificador_longo();
    testar_comando_completo();

    /* CREATE INDEX */
    testar_palavras_index_on();
    testar_index_on_nao_sao_nao_suportados();
    testar_prefixos_de_index_on_sao_identificadores();
    testar_create_index_posicoes();
    testar_create_index_case_insensitive();
    testar_create_index_sem_espacos_nos_parenteses();
    testar_create_index_varias_linhas();
    testar_create_index_varias_colunas();
    testar_create_index_nome_reservado();
    testar_create_index_nomes_invalidos();
    testar_create_index_nome_longo();
    testar_create_index_nao_suportado();
    testar_create_table_e_index_em_sequencia();

    imprimir_resumo();

    return testes_falhos == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}