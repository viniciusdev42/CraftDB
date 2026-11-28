/* ========= TESTE EXPRESSION_EVALUATOR =========================
 * 
 * Valida construtores de Value, construcao de expressoes literais,
 * colunas e comparacoes, avaliacao de expressoes e clausulas WHERE,
 * alem de cenarios de erro de tipo, coluna inexistente e argumentos.
 * =================================================================
 *
 * Testa as seguintes operacoes:
 *  1. valor_int
 *  2. valor_char
 *  3. valor_bool
 *  4. nome_tipo_valor
 *  5. iniciar_avaliador
 *  6. expr_literal
 *  7. expr_coluna
 *  8. expr_comparacao
 *  9. avaliar_expressao
 * 10. avaliar_where
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../modules/executor/evaluator/expression_evaluator.c"

static int total = 0;
static int falhas = 0;
static int mostrar_passou = 1; /* 1 = exibe PASSOU em cada CHECK; 0 = exibe apenas FALHOU */

#define CHECK(cond)                                                               \
    do {                                                                          \
        total++;                                                                  \
        if (cond) {                                                               \
            if (mostrar_passou) {                                                 \
                printf("  [PASSOU] #%02d  %s\n", total, #cond);                  \
            }                                                                     \
        } else {                                                                  \
            falhas++;                                                             \
            printf("  [FALHOU] #%02d  %s (linha %d)\n", total, #cond, __LINE__); \
        }                                                                         \
    } while (0)

#define SECAO(titulo) printf("\n=== %s ===\n", (titulo))

/* Row montada na mao: alunos(id INT = 30, nome CHAR = "Caio") */
static void montar_row(Row *row)
{
    memset(row, 0, sizeof *row);
    strcpy(row->tabela, "alunos");

    CampoRow *c = &row->campos[row->numero_campos++];
    strcpy(c->nome, "id");
    c->tipo    = TOKEN_INT;
    c->tamanho = (int)sizeof(int32_t);
    c->inteiro = 30;

    c = &row->campos[row->numero_campos++];
    strcpy(c->nome, "nome");
    c->tipo    = TOKEN_CHAR;
    c->tamanho = TAM_CHAR;
    strcpy(c->texto, "Caio");
}

/* Faz o parse de um SELECT e avalia o WHERE. Devolve 1/0, ou -1 se der erro. */
static int where(const Row *row, const char *sql)
{
    Parser    parser;
    Comando   cmd;
    Avaliador av;
    int       resultado;

    iniciar_parser(&parser, sql);
    iniciar_avaliador(&av);
    if (!parse_comando(&parser, &cmd))
        return -2;
    if (avaliar_where(&av, &cmd, row, &resultado) != 0)
        return -1;
    return resultado;
}

/* ---------------------------------------------------------------- */

static void test_construtores_de_value(void)
{
    SECAO("construtores de Value");
    Value i = valor_int(42);
    Value c = valor_char("abc");
    Value b = valor_bool(7);

    CHECK(i.tipo == VALOR_INT  && i.inteiro == 42);
    CHECK(c.tipo == VALOR_CHAR && strcmp(c.texto, "abc") == 0);
    CHECK(b.tipo == VALOR_BOOL && b.booleano == 1); /* normaliza para 0/1 */
    CHECK(strcmp(nome_tipo_valor(VALOR_INT), "INT") == 0);
}

static void test_literal_e_coluna(void)
{
    SECAO("literal e coluna");
    Row row; montar_row(&row);
    Avaliador av; iniciar_avaliador(&av);
    Value v;

    Expressao lit = expr_literal(valor_int(10));
    CHECK(avaliar_expressao(&av, &lit, &row, &v) == 0);
    CHECK(v.tipo == VALOR_INT && v.inteiro == 10);

    Expressao col_id = expr_coluna("ID"); /* sem diferenciar maiusculas */
    CHECK(avaliar_expressao(&av, &col_id, &row, &v) == 0);
    CHECK(v.tipo == VALOR_INT && v.inteiro == 30);

    Expressao col_nome = expr_coluna("nome");
    CHECK(avaliar_expressao(&av, &col_nome, &row, &v) == 0);
    CHECK(v.tipo == VALOR_CHAR && strcmp(v.texto, "Caio") == 0);
}

static void test_erros_de_coluna(void)
{
    SECAO("erros de coluna");
    Row row; montar_row(&row);
    Avaliador av; iniciar_avaliador(&av);
    Value v;

    Expressao inexistente = expr_coluna("idade");
    CHECK(avaliar_expressao(&av, &inexistente, &row, &v) == -1);
    CHECK(strstr(av.mensagem, "idade") != NULL);

    CHECK(avaliar_expressao(&av, &inexistente, NULL, &v) == -1); /* sem Row */
}

static void test_comparacao_int(void)
{
    SECAO("comparacao INT");
    Row row; montar_row(&row);
    Avaliador av; iniciar_avaliador(&av);
    Value v;

    Expressao col = expr_coluna("id");
    Expressao dez = expr_literal(valor_int(10));
    Expressao trinta = expr_literal(valor_int(30));

    Expressao maior_igual = expr_comparacao(TOKEN_MAIOR_IGUAL, &col, &dez);
    CHECK(avaliar_expressao(&av, &maior_igual, &row, &v) == 0);
    CHECK(v.tipo == VALOR_BOOL && v.booleano == 1);

    Expressao menor = expr_comparacao(TOKEN_MENOR, &col, &dez);
    CHECK(avaliar_expressao(&av, &menor, &row, &v) == 0);
    CHECK(v.booleano == 0);

    Expressao igual = expr_comparacao(TOKEN_IGUAL, &col, &trinta);
    CHECK(avaliar_expressao(&av, &igual, &row, &v) == 0);
    CHECK(v.booleano == 1);

    Expressao diferente = expr_comparacao(TOKEN_DIFERENTE, &col, &trinta);
    CHECK(avaliar_expressao(&av, &diferente, &row, &v) == 0);
    CHECK(v.booleano == 0);
}

static void test_comparacao_char(void)
{
    SECAO("comparacao CHAR");
    Row row; montar_row(&row);
    Avaliador av; iniciar_avaliador(&av);
    Value v;

    Expressao col   = expr_coluna("nome");
    Expressao caio  = expr_literal(valor_char("Caio"));
    Expressao minus = expr_literal(valor_char("caio"));
    Expressao dora  = expr_literal(valor_char("Dora"));

    Expressao igual = expr_comparacao(TOKEN_IGUAL, &col, &caio);
    CHECK(avaliar_expressao(&av, &igual, &row, &v) == 0 && v.booleano == 1);

    Expressao sensivel = expr_comparacao(TOKEN_IGUAL, &col, &minus);
    CHECK(avaliar_expressao(&av, &sensivel, &row, &v) == 0 && v.booleano == 0);

    Expressao menor = expr_comparacao(TOKEN_MENOR, &col, &dora); /* "Caio" < "Dora" */
    CHECK(avaliar_expressao(&av, &menor, &row, &v) == 0 && v.booleano == 1);
}

static void test_erro_de_tipo(void)
{
    SECAO("erro de tipo");
    Row row; montar_row(&row);
    Avaliador av; iniciar_avaliador(&av);
    Value v;

    Expressao col = expr_coluna("nome");
    Expressao dez = expr_literal(valor_int(10));
    Expressao cmp = expr_comparacao(TOKEN_IGUAL, &col, &dez);

    CHECK(avaliar_expressao(&av, &cmp, &row, &v) == -1);
    CHECK(strstr(av.mensagem, "incompativeis") != NULL);
}

static void test_argumentos_invalidos(void)
{
    SECAO("argumentos invalidos");
    Avaliador av; iniciar_avaliador(&av);
    Value v;
    Expressao lit = expr_literal(valor_int(1));
    Expressao sem_filhos = expr_comparacao(TOKEN_IGUAL, NULL, NULL);

    CHECK(avaliar_expressao(&av, NULL, NULL, &v) == -1);
    CHECK(avaliar_expressao(&av, &lit, NULL, NULL) == -1);
    CHECK(avaliar_expressao(&av, &sem_filhos, NULL, &v) == -1);
}

static void test_avaliar_where(void)
{
    SECAO("avaliar_where");
    Row row; montar_row(&row);

    CHECK(where(&row, "SELECT * FROM alunos;") == 1); /* sem WHERE */
    CHECK(where(&row, "SELECT * FROM alunos WHERE id = 30;") == 1);
    CHECK(where(&row, "SELECT * FROM alunos WHERE id > 30;") == 0);
    CHECK(where(&row, "SELECT * FROM alunos WHERE id >= 10 AND nome = 'Caio';") == 1);
    CHECK(where(&row, "SELECT * FROM alunos WHERE id >= 10 AND nome = 'Ana';") == 0);
    CHECK(where(&row, "SELECT * FROM alunos WHERE id = 'abc';") == -1); /* erro de tipo */
}

int main(int argc, char **argv)
{
    if (argc > 1 && (strcmp(argv[1], "-q") == 0 || strcmp(argv[1], "--quiet") == 0)) {
        mostrar_passou = 0;
    }

    test_construtores_de_value();
    test_literal_e_coluna();
    test_erros_de_coluna();
    test_comparacao_int();
    test_comparacao_char();
    test_erro_de_tipo();
    test_argumentos_invalidos();
    test_avaliar_where();

    printf("\n--------------------------------------------------\n");
    printf("Resumo: %d verificacoes | %d passaram | %d falha(s)\n",
           total, total - falhas, falhas);
    return falhas == 0 ? 0 : 1;
}