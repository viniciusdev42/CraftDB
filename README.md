# CraftDB

## Introdução

O **CraftDB** é um banco de dados desenvolvido em C a fim de compreender como páginas,caches,árvores B+,parsers,catálogos,executores e filtros funcionam a partir do baixo nível.

O intuito desse projeto não é desenvolver uma alternativa ao SQLite,mas sim criar algo simples capaz de ser entendido e executado por um sistema com especificações modestas.

Ele implementa,de baixo para cima,as camadas tradicionais de um sistema de banco de dados

``` 
         Texto SQL
             │
             ▼
┌──────────────────────────────┐
│ Tokenizer  →  Parser         │  análise léxica e sintática  → AST (Comando)
└──────────────┬───────────────┘
               ▼
┌──────────────────────────────┐
│ Catálogo + Validador         │  análise semântica (tabelas, colunas, tipos)
└──────────────┬───────────────┘
               ▼
┌──────────────────────────────┐
│ Planejador (execution_plan)  │  escolhe Index Scan ou Table Scan por custo
└──────────────┬───────────────┘
               ▼
┌──────────────────────────────┐
│ Operadores (modelo iterador) │  TableScan + Filter   |   IndexScan
│ Avaliadores de WHERE         │  produzem Rows (tuplas lógicas)
└──────────────┬───────────────┘
               ▼
┌──────────────────────────────┐
│ QueryResult                  │  resultado materializado + projeção
└──────────────┬───────────────┘
			   ▼
┌──────────────────────────────┐
│ Árvore B+  (1 nó = 1 página) │   armazenamento de tabelas
├──────────────────────────────┤
│ Cache de páginas (LRU)       │   pin/unpin, dirty, STEAL / NO-FORCE
├──────────────────────────────┤
│ Sistema de Páginas (page.c)      leitura/escrita de páginas de 4 KB
└──────────────┬───────────────┘
               ▼
 arquivos .dat / .idx / catalogo.cat

```

----
### Propriedades

1. O CraftDB suporta os comandos `CREATE TABLE,CREATE INDEX,INSERT INTO ... VALUES(...),SELECT*`.

2. O CraftDB só suporta os tipos `INT` e `CHAR`.

3. O CraftDB suporta os operadores `=,!=,<>,<,>,<=,>=` 

4. O CraftDB não suporta `UPDATE,DELETE,DROP,JOIN,OR,ORDER BY,GROUP BY,COUNT,SUM`. 

---
### Organização

O código do CraftDB está organizado em três diretórios: `main,modules,test` 

``` 
├── main
│   └── main.c
├── modules
│   ├── catalog
│   │   └── catalog.c
│   ├── executor
│   │   ├── evaluator
│   │   │   ├── expression_evaluator.c
│   │   │   └── predicate_evaluator.c
│   │   ├── executor
│   │   │   └── query_executor.c
│   │   ├── filter
│   │   │   └── filter.c
│   │   ├── plan
│   │   │   └── execution_plan.c
│   │   ├── result
│   │   │   └── query_result.c
│   │   ├── row
│   │   │   └── row.c
│   │   ├── scan
│   │   │   ├── index_scan.c
│   │   │   └── table_scan.c
│   │   └── validator
│   │       └── query_validator.c
│   ├── index
│   │   └── b_plus_tree.c
│   ├── parser
│   │   ├── parser.c
│   │   └── tokenizer.c
│   └── storage/
│       ├── cache.c
│       └── page.c
└── test
    ├── b plus
    │   └── b_plus_test.c
    ├── cache
    │   ├── cache_test_1.c
    │   ├── cache_test_2.c
    │   ├── cache_test_3.c
    │   └── cache_test.sh
    ├── catalog
    │   └── catalog_test.c
    ├── execution plan
    │   └── execution_plan_test.c
    ├── expression evaluator
    │   └── expression_evaluator_test.c
    ├── filter
    │   └── filter_test.c
    ├── index scan
    │   └── index_scan_test.c
    ├── page
    │   └── page_test.c
    ├── parser
    │   └── parser_test.c
    ├── predicate evaluator
    │   └── predicate_evaluator_test.c
    ├── query executor
    │   └── query_executor_test.c
    ├── query result
    │   └── query_result_test.c
    ├── query validator
    │   └── query_validator_test.c
    ├── row
    │   └── row_test.c
    ├── table scan
    │   └── table_scan_test.c
    └── tokenizer
        └── tokenizer_test.c
```

1. Todos os arquivos-fonte são incluidos através de caminhos relativos `#include ../` para serem compilados em uma única unidade `main`.

2. Cada arquivo possuí um *include guard*.

3. As funções internas são `static` e visíveis só aos arquivos que as incluem

4. Cada módulo possuí um `main` de demonstração **desligado por padrão**,sendo ativado com uma macro própria `-D` 

---
## Módulos de Sistema

O CraftDB é desenvolvido a partir de 5 módulos,cada um representando uma **funcionalidade implementada**.Cada implementação é feita a partir do módulo anterior.

---
### Módulo 1 - Página

Trata-se de um **sistema de armazenamento de páginas**,o qual é responsável por alocar bytes em unidades chamadas de páginas,as quais estão armazenadas de forma física no disco.

É o módulo de mais baixo nível,sendo a base para o desenvolvimento e o funcionamento dos módulos seguintes. 

Todos os registros são serializados byte-a-byte em **little-endian**.

Cada operação **abre e fecha** o arquivo e cada escrita armazena os dados em disco.

Ele utiliza **travas de intervalo de bytes** que cobrem os bytes exatos de uma página `n`,garantindo que uma escrita em `n` não dispute os bytes com outra página.

---
### Módulo 2 - Cache

Trata-se de um mecanismo de **cache**,o qual é responsável por acelerar as leituras realizadas pelo banco às páginas.

Ele adota as políticas **STEAL** e **NO-FORCE**,junto do algoritmo **LRU**.Dessa forma,as páginas sujas podem ser gravadas em disco antes de um `COMMIT`.

Ele utiliza *frames* para armazenar páginas que foram carregadas do disco para a memória principal,mantendo-as em um **buffer** para que possam ser lidas sem precisar acessar o disco. 

Cada frame contém uma página que foi carregada do disco.

Um *hit* ocorre quando a página que precisa ser acessada **está** no frame,dispensando a busca no disco.

Um *miss* ocorre quando a página que precisa ser lida **não está** no frame,obrigando o banco a ir buscá-la no disco e carregá-la em um frame.

Quando o limite de frames é atingido,o cache é **descarregado** e as páginas que foram modificadas são gravadas no disco. 

---
### Módulo 3 - Árvore B+

Trata-se de uma estrutura de dados utilizada para organizar índices e permitir que as consultas possam encontrar os registros de forma rápida,sem precisar pecorrer a tabela inteira. 

Ela é organizada em três tipos de nós:

1. **raiz**: ponto inicial de busca

2. **nós internos**: direcionam as buscas

3. **nós folhas**: armazenam  chaves ordenadas e referências para os registros

Cada nó folha é **encadeado** para facilitar consultas que trabalham com **intervalos**.

O layout da B+ do CraftDB é representado da seguinte forma:

```
Arquivo da tabela (ex.: alunos.dat)

Página 0  → METADADOS: bytes 0..3 = número da página RAIZ (little-endian)
Página 1… → nós da árvore (internos e folhas)

Cabeçalho do nó (16 bytes):
  [ 0.. 3] tipo           (NO_INTERNO = 0 | NO_FOLHA = 1)
  [ 4.. 7] numero_chaves  (quantidade em uso)
  [ 8..11] proxima        (folha: próxima folha, ou -1; interno: não usado)
  [12..15] reservado

NÓ FOLHA   [16 ..]  MAX_CHAVES registros de 68 bytes
NÓ INTERNO [16 ..]  chaves[MAX_CHAVES] (int32)  +  filhos[MAX_CHAVES + 1] (int32)
```

Quando um nó folha ultrapassa o `MAX_CHAVES`,ele é dividido: metade superior vai para uma página nova,encadeada logo após a original ; e a menor chave da nova folha **é copiada** para o nó pai.

Se um nó interno ultrapassar o limite de chaves,ele também se divide,mas a chave do meio **sobe** em vez de permanecer em um dos nós.

**Não há** fusão ou redistribuição de nós.

Esse módulo não acessa a estrutura da página,ele a **desserializa** para a memória durante uma leitura,e a **serializa** para o disco durante uma escrita. 

---
### Módulo 4 - Parser + Catálogo

Trata-se de um conjunto de estruturas usadas para processar **comandos SQL**. Esse módulo é composto por Tokenizer,Parser e Catálogo.

---
#### Tokenizer

O tokenizer é o componente que lê o texto bruto caractere por caractere e o transforma em uma sequência de **tokens**. 

Ele ignora espaços em brancos (excessivos),quebras de linha e comentários,agrupando caracteres válidos de acordo com as **regras léxicas** do SQL.

Se o tokenizer encontra um caractere inválido (que não pertence ao vocabulário do SQL),ele interrompe o processo de tokenização imediatamente e retorna um erro léxico.

---
#### Parser

O parser é o componente que recebe a sequência linear de tokens geradas pelo tokenizer e a analisa com base nas **regras gramaticais** do SQL. 

A sua função é garantir que a estrutura do comando siga as regras gramaticais e montar uma representação hierárquica chamada de **Árvore de Sintaxe Abstrata (AST)**.

Em uma AST,uma query pode ser representada da seguinte forma:

* **Nó Raiz:** `SELECT`

* **Projeção (Colunas):** `[id, nome]`

* **Origem (Tabela):** `[usuarios]`

* **Filtro (Condição):** operador `>`

* **Operando Esquerdo:** coluna `idade`

* **Operando Direito:** literal `18`

Se você digitar algo estruturalmente incorreto, como `SELECT FROM usuarios WHERE;`, o parser identificará que a cláusula `SELECT` veio sem colunas ou que o operador `WHERE` está incompleto. 

Ele rejeita a consulta e gera um **erro de sintaxe**, indicando inclusive a linha ou posição aproximada do erro.

----
#### Catálogo

O catálogo guarda os **metadados** do banco: quais tabelas existem,quais colunas cada tabela possuí,o tipo de dado,o tamanho em bytes e a posição de cada coluna de acordo com o registro (página),sendo a **ponte** entre o parser e o executor.

Ele possuí algumas regras quanto a criação de tabelas,impedindo a criação de tabelas com nomes de comandos,pois estes são palavras reservadas definidos pelo tokenizer.

O catálogo apresenta limitações quanto a criação de colunas das tabelas,obrigando a primeira coluna armazenar dados do tipo `INT`.

Cada tabela pode ter só duas colunas: uma pra chave primária (`id`) e outra para o valor(`INT/CHAR`) do registro.

Os nomes das tabelas **não diferenciam** maiúsculas de minúsculas.

As tabelas e os índices são armazenados em arquivos `.dat`,permitindo salvar,consultar e modificar informações de forma simples.

---
### Módulo 5 - Executor + Filtro

Coordena o fluxo de dados entre a camada de armazenamento (`page,cache`) e as camadas superiores (`catalog`). 

Ele é composto por diversos submódulos,os quais atuam como **infraestrutura de suporte** para executar consultas de forma tipada.

---
#### Row

É a **representação lógica** das linhas de uma tabela.

Na camada lógica,ela é interpretada como um **conjunto de valores ordenados** pertencentes a uma coluna,enquanto que na camada física,ela é interpretada como um **registro** de uma página.

A row não existe de forma solta no disco: para que o banco possa ler,escrever,atualizar e recuperar dados de forma eficiente,é preciso passá-la por um pipeline de traduções entre a camada lógica e a camada física.

Quando a consulta de uma row é realizada,o motor verifica se a página que possuí a row já está no *buffer pool*. Se não estiver,a página é trazida do disco para a RAM. O banco procura o registro (row) através dos slots presentes no cabeçalho da página.

Cada acesso aos registros é feito através da posição ou do identificador da coluna. 

O nome de uma row **não é** case-sensitive.

---
#### Query Validator

É o componente que recebe a `AST` do parser,valida operadores e tipos e retorna uma `Consulta Validada`. 

Enquanto o parser verifica se a gramática do SQL está correta,o query validator consulta o catálogo para checar se as tabelas,colunas e linhas do comando existem e se os tipos de dados  são compatíveis.

Ele não altera o catálogo e nem acessa o disco,ele só serve pra **validar e rejeitar consultas**.

A lógica do fluxo do query validator é a seguinte:

1. O *tokenizer/parser* transforma o texto da consulta em tokens e posteriormente em uma AST

2. O *query validator* cruza a estrutura da consulta com os metadados do banco,incluindo tabelas,colunas e tipos.

3. O *query validator* verifica se as tabelas e colunas existem,associa cada coluna à sua respectiva tabela (sinalizando se houver duplicações de coluna),verifica comparações,operações aritméticas e compatibilidade de tipos em inserções.

4. O *query validator* retorna uma `ConsultaValidada` que pode ser usada em um plano de execução.

Qualquer consulta que for invalidada será interrompida sem gastar qualquer tempo de CPU,memória ou E/S.

---
#### Expression Evaluator

É o componente que avalia as expressões da `AST` do parser. 

Cada expressão é uma combinação de valores literais,referências a colunas,variáveis e operadores,sendo avaliadas pelo banco para produzir um resultado (`Value`) tipado.

Os principais tipos de expressões em um banco de dados são:

1. **Literais**: valores fixos,como `100,'Nome',NULL` 

2. **Referência a colunas**: valores de uma coluna específica,como `preco`

3. **Aritméticas**: combinam números com operadores (`+,-,*,/`),como `preco * quantidade` 

4. **Comparação**: comparam valores (*literais*) através de operadores (`=,!=,>,<,>=,<=`),como `quantidade > 100`

5. **Booleanas**: combinam condições como `AND,OR,NOT` para obter valores,como `status = 'PAGO' AND valor > 500`

No projeto elas são usadas principalmente durante as consultas,para obter determinados registros.

A lógica de fluxo do expression evaluator é a seguinte:

1. O parser converte a expressão em uma árvore de expressão,a fim de avaliar as expressões de forma organizada,respeitando a procedência dos operadores.

2. O motor do banco liga cada referência de coluna ao esquema da tabela e valida se os tipos são compatíveis

3. Se uma condição de uma expressão com `AND` for falsa,o evaluator descarta a expressão para economizar processamento. Essa estratégia é chamada de **curto-circuito**

4. Os nós da árvore de expressão são pecorridos de baixo para cima para que cada linha chegue ao operador anterior.

---
#### Predicate Evaluator

É o componente que avalia expressões booleanas que determinam se uma determinada condição é verdadeira,falsa ou desconhecida para cada linha. Essas expressões são chamadas de **predicados** e são usadas para afirmar algo sobre os dados.

Uma condição lógica pode ser interpretada como um predicado,podendo ser simples ou composta por outros predicados ligados por `AND,OR,NOT`. Um exemplo de predicado simples é `idade >= 18`. Um exemplo de predicado composto é `regiao = 'Norte' AND valor > 1000`.

Os predicados são usados principalmente pelo `WHERE` para filtrar linhas antes de projeções,agrupamentos ou ordenações.

No SQL,um predicado possuí três estados:

1. `TRUE`: significa que a condição foi satisfeita

2. `FALSE`: significa que a condição não foi satisfeita

3. `UNKOWN`: significa que a condição envolveu uma coluna com valor `NULL`  

Em cláusulas como `WHERE`,só as linhas cujo predicado é avaliado como `TRUE` são passadas adiante. Em expressões compostas com `AND` e `OR`,o resultado segue a tabela verdade:

1. `FALSE AND UNKOWN = FALSE`

2. `TRUE OR UNKOWN = TRUE` 

Quando um `AND` é `FALSE`,ou um `OR` é `TRUE`,o restante não precisa ser avaliado pelo motor.

---
#### Query Result

É o componente responsável por consumir o resultado de um `SELECT` e retornar um conjunto de dados na forma de uma **tabela temporária** após a execução de uma consulta. 

A estrutura da tabela temporária mantém o mesmo formato de linhas e colunas do modelo relacional. Ela pode conter literais,valores filtrados (`WHERE`) ou expressões. 

A tabela temporária permanece na memória principal durante as leituras,sendo salva só quando é explicitamente gravada em uma nova tabela no catálogo.

O query result expõe só as linhas e colunas permitidas pela consulta,evitando entregar tabelas inteiras (que podem conter dados sensíveis) ao usuário.

---
#### Table Scan

É o componente responsável por realizar a operação de **varredura sequencial**,pecorrendo todas as linhas de uma tabela para encontrar só os registros que atendem uma determinada condição.

O fluxo de execução de um table scan é o seguinte:

1. O motor de armazenamento identifica as páginas no disco que contém os registros da tabela.

2. O banco carrega as páginas que contém os registros necessários em um buffer pool.

3. Para cada registro de uma página,o motor avalia os predicados,incluindo filtros de `WHERE`

4. Os registros que atendem às condições são retornados como um query result

A complexidade de leitura do table scan **cresce de forma linear** em relação ao tamanho da tabela: se o volume de dados for dobrado,a varredura levará o dobro do tempo.

A operação de varredura sequencial é útil nas seguintes situações:

1. Quando **não houver índices**

2. Quando a **tabela for pequena**

3. Quando a consulta for retornar a **maior parte** de uma tabela

---
#### Index Scan

É o componente responsável por realizar uma operação de **varredura por índice** para localizar os registros por meio de suas posições (índices) na **Árvore B+**.

A B+ possuí propriedades essenciais para a varredura por índice,como:

- Os nós internos **não** guardam ponteiros para os registros. Isso ajuda a manter a árvore baixa,exigindo poucos níveis de leitura,mesmo se houver milhões de registros.

-  As **chaves** indexadas aparecem **ordenadas** no nível das folhas,junto com a referência para o registro. 

Com base nisso,a operação ocorre da seguinte forma:

1. A consulta desce da raiz até a folha por meio de comparações nas chaves dos nós internos

2. Se houver um intervalo,o motor avança pelas folhas encadeadas enquanto a condição for verdadeira

3. Ao localizar a chave e a sua referência para o registro da tabela,o motor pode utilizá-la para buscar os demais registros (caso necessário)

O banco pode usar o cache para consultar os índices,de modo que ele possa acessar os registros de forma ágil.

Em síntese,o index scan é uma operação de leitura que utiliza índices para localizar registros por meio da B+,que é a estrutura que organiza esses índices.

---
#### Filter

É o componente responsável por avaliar uma condição lógica sobre as linhas de uma tabela,de modo a selecionar só os registros que atendem ao critério,descartando os demais.

Quando uma consulta é executada,o banco passa por etapas para avaliá-la:

1. O `WHERE` mantém só as expressões booleanas (predicados) cujo resultado é `TRUE`

2. Se houver índices,o motor salta direto para os trechos relevantes (index scan),em vez de varrer tudo (table scan).

3. Como os registros estão nas páginas ou no cache,o operador de filtro avalia os campos das linhas conforme elas são materializadas

---
#### Execution Plan

É o componente responsável por elaborar as etapas que o banco utiliza para executar uma consulta SQL.

O plano é representado como uma árvore de operadores físicos **lida de baixo para cima**:

1. Cada consulta SQL vira uma representação interna(**expressão de álgebra relacional**) e passa por simplificações lógicas

2. O otimizador calcula o custo estimado do plano,com base no número de leituras feitas no disco (ou na memória) e no uso da CPU

3. O plano que possuir o menor custo é selecionado,sendo armazenado em cache para ser reutilizado por execuções futuras com parâmetros semelhantes

4. O motor de execução percorre a árvore de operadores,processando lotes de linhas até entregar o resultado final.

---
#### Query Executor

É o componente responsável por executar uma consulta SQL,seguindo um plano de execução(*execution plan*) e produzindo resultados na forma de tabelas(*query result*).

O plano é representado como uma **árvore de operadores**: cada operador recebe dados de um ou dois operadores filhos e emite registros para o operador pai. A forma como os dados fluem entre os nós define o modelo de execução.

Como o CraftDB segue o **Modelo Iterator**: o operador raiz pede a próxima linha ao filho por meio de funções `next()` e cada operador pega as linhas sob demanda de baixo para cima. É um modelo **simples** que consome pouca memória(solicita um registro por vez),mas que faz muitas chamadas de função por linha.

---
## Autores

 1. Vinicius da Silva e Silva (**Proprietário**)

2. Kawe Alexander Sampaio da Silva (**Contribuidor**)

---
## Como Funciona

### Introdução

O `main.c` é o **ponto de entrada** do CraftDB,orquestrando todos os módulos existentes de modo a gerenciar o ciclo de vida do sistema e as interações com o usuário. As suas responsabilidades são:

1. **Abrir o banco**: iniciar o cache,carregar o catálogo e criar tabelas e índices.

2. **Ler comandos**: ler e interpreta comandos SQL e de controle de shell,como `.tables, .schema, .plan, .stats, .exit`, **linha a linha**,provenientes do terminal ou de um arquivo SQL.

3. **Executar o pipeline de cada consulta**: uma consulta passa pelo parser,query validator,execution plan,query executor e query result

4. **Renderizar o resultado**: a tabela é formatada e exibida no terminal

5. **Encerrar o banco**: após um `.exit` tudo é gravado no disco

---
### Compilação

O `main` pode ser compilado com as seguintes opções:

| Opção    | Efeito                                                                             |
| -------- | ---------------------------------------------------------------------------------- |
| `-d DIR` | Usa `DIR` como diretório de dados (criado se não existir). Padrão: diretório atual |
| `-i`     | Continua em modo interativo depois de executar os arquivos                         |
| `-q`     | Não repete (eco) os comandos lidos de arquivos ou pipe                             |
| `-h`     | Mostra a ajuda                                                                     |

-  Caso não haja arquivos,ele lê da **entrada padrão**. Se for em um terminal,ele mostra o prompt `craft>` 

-  Se houver um arquivo,ele executa um por um **em ordem** e encerra,a menos que o parâmetro `-i` seja usado

-  Os códigos de saída são: `0` enquanto houver uso interativo ; `1` se a execução não for interativa e houver algum erro ; `2` se houver **falhas fatais** de abertura,como catálogo inválido,arquivo `.sql` inexistente ou diretório inacessível.

- Os arquivos `.sql` são abertos antes de `chdir` para `-d`,de modo que os caminhos relativos continuem valendo.

---
### Sessão

A `Sessao` concentra o estado do shell,possuindo os seguintes campos:

1. `cat`: ponteiro para o catálogo.

2. `mostrar_plano`: liga/desliga a exibição do plano (`.plan on|off`).

3. `eco`: repete o comando lido; ativo em scripts e pipes.

4. `profundidade`: nível de aninhamento de `.read` (máximo 8, para evitar recursão infinita).

Além desses campos,a struct também guarda **contadores de sessão** para comandos SQL,linhas retornadas, erros e tempo total de consulta.

A sessão também armazena dados do **último** `SELECT`,como: tabela, método de acesso, motivo da escolha, se o cursor foi degradado, linhas lidas/descartadas/emitidas, acertos/faltas de cache, leituras de disco e tempo.

---
### Abertura do Banco

Quando o banco é aberto,ele executa a sequência:

1. **`inicializar_cache()`**: prepara os frames do cache.

2. **`catalogo_carregar`**:
   - retorno `< 0`: catálogo inválido, erro fatal;
   - retorno `0`: catálogo inexistente; é criado vazio imediatamente com `catalogo_salvar`;
   - retorno `1`: catálogo carregado.

3. **Para cada tabela**: a função `selecionar_arquivo_tabela` aponta a página para o arquivo de catálogo `.dat` e executa `inicializar_arvore`, que cria a B+ se o arquivo for novo ou reabre se ela já existe. Em seguida o cache é descarregado (`descarregar_todo_cache`) e sincronizado (`sincronizar_dados`), para que os arquivos recém-criados estejam em disco. Por fim, `bplus_verificar_operacoes` confere se a árvore está legível.

4. **Para cada índice**: aplica-se as funções `reiniciar_cache`, `configurar_arquivo(<idx>)`, `inicializar_arvore`, `descarregar_cache`,` sincronizar_dados`. Um índice ausente é recriado como uma árvore vazia.

- Falhas em uma tabela ou em um índice isolado geram **aviso** em `stderr` e a abertura continua. Só um catálogo inválido ou impossível de criar gera um erro fatal.

- O cache não sabe a qual arquivo cada frame pertence. Por isso, antes de trocar o arquivo ativo, o cache é sempre reiniciado (o que grava páginas sujas)

---
### Fluxo de Entrada

1. `cli_executar_fluxo`: Lê a fonte (`stdin` ou arquivo) com `getline`, uma linha por vez, e entrega cada uma à `cli_processar_linha`. Se houver terminal, mostra `craft> ` (ou `...> ` quando há um comando SQL pendente). Ao fim da entrada, se sobrou texto sem `;`, registra o erro `comando incompleto(faltou ';')`

2. `cli_processar_linha`: Se **não há SQL pendente** e a linha começa com `.`, ela tratada como um **comando de controle** e vai para `cli_comando_shell`.Caso contrário, os caracteres são **acumulados** em um buffer (`Acumulador`, que cresce com `realloc`):

	- `--` fora de string inicia um comentário até o fim da linha; 
 
	 - espaços iniciais são ignorados;
 
	 - aspas simples alternam o estado "dentro de literal", de modo que um `;` dentro de `'...'` não termina o comando;
 
	 - o estado de literal é zerado em cada quebra de linha, pois literais `CHAR` não atravessam linhas (uma aspa esquecida não trava a sessão; o parser reporta o erro);
 
	 - ao encontrar `;` fora de literal, o comando é executado e o buffer é limpo. Assim, um comando pode ocupar várias linhas e uma linha pode conter vários comandos.

---
### Comando SQL

Um comando SQL segue o seguinte pipeline:

```
texto SQL
   │  cli_executar_sql      tokenizer + parser  → Comando (AST)
   ▼
cli_despachar
   ├─ CREATE INDEX ─────────► cli_create_index   (regras do próprio catálogo)
   ├─ SELECT ───────────────► cli_select         (pipeline completo, abaixo)
   └─ CREATE TABLE / INSERT ► validar_consulta ► cli_create_table / cli_insert
```

Qualquer erro sai em `stderr` no formato `Erro (fase): mensagem`, com as fases `sintaxe`, `validacao`, `planejamento`, `execucao` etc., e **incrementam o contador de erros**.

- O `CREATE TABLE` é validado por `validar_consulta`. Se o `.dat` da tabela **já existe** mas a tabela não está no catálogo, recusa a criação. O `catalogo_executar` registra a tabela e cria a B+. O `catalogo_salvar` persiste o catálogo. Se falhar, **desfaz** a operação (remove o arquivo e decrementa `numero_tabelas`)

- O `CREATE INDEX` não é reconhecido por `validar_consulta`,o comando vai direto para `catalogo_executar`,que **aplica as próprias validações**. Se não for possível salvar o catálogo,o índice será desfeito com `desfazer_ultimo_indice`.

- O `INSERT` é validado e executado por `catalogo_executar`. Quaisquer chaves duplicadas,tipos incompatíveis e quantidade de valores errada são rejeitados pelo catálogo.

- Um `SELECT` segue 8 etapas:

1. `validar_consulta`: **validação semântica** (tabela, colunas, tipos dos literais).

2. `plano_criar`: **escolha do plano** (index scan ou table scan)

3. `plano_imprimir`: **impressão do plano**, se `.plan on` ou `.plan SELECT ...`

4. `qr_iniciar`: **criação do query result** com os metadados das colunas (`SELECT *`)

5. `plano_abrir`: **abertura do cursor** do operador escolhido

6. `plano_next` + `qr_adicionar_row`: **laço de tuplas**: cada `Row` é projetada e adicionada

7. `plano_fechar`: **fechamento do cursor**, em todos os caminhos

8. `cli_renderizar`: **coleta de estatísticas** e renderização

- Nada é lido do disco **se** a validação falhar.

- O cursor é fechado **mesmo em caso de erro**, então nenhum pin de cache fica pendente.

- Em **caso de erro**, o query result é liberado (`qr_liberar`) e **nada é impresso**.

- Se o plano escolheu index scan mas o cursor foi degradado para table scan, isso é **indicado quando o plano está sendo exibido**.

- `cli_renderizar` imprime o query result como uma tabela com bordas:

```
+----+------+
| id | nome |
+----+------+
| 10 | Ana  |
| 20 | Bia  |
+----+------+
(2 linha(s), 0.10 ms)
```

 A largura de cada coluna é o maior entre o nome e todos os valores (medida em duas passagens).

As colunas `INT` são alinhadas à direita (**inclusive o cabeçalho**); colunas `CHAR`, à esquerda.

Um resultado vazio **mostra só o cabeçalho**; o rodapé informa o número de linhas e o tempo do pipeline (excluindo a impressão).

---
### Encerramento

O CraftDB é encerrado após um comando de shell `.exit` ou quando o script `.sql` acaba. Com isso,todas as páginas sujas no cache são gravadas no disco,os dados são sincronizados e gravados no catálogo.

---
### Comandos de Shell

| Comando                  | Descrição                                                                                                                                           |
| ------------------------ | --------------------------------------------------------------------------------------------------------------------------------------------------- |
| `.tables`                | Lista tabelas com número de colunas, arquivo e índices associados                                                                                   |
| `.schema [tabela]`       | Reconstrói `CREATE TABLE` (com o intervalo de bytes de cada coluna no registro de 8 bytes) e `CREATE INDEX`; sem argumento, mostra todas as tabelas |
| `.plan`                  | Mostra se a exibição do plano está ligada                                                                                                           |
| `.plan on` / `.plan off` | Liga/desliga a exibição do plano antes de cada `SELECT`                                                                                             |
| `.plan SELECT ...;`      | Mostra o plano sem executar a consulta (o `;` final é opcional)                                                                                     |
| `.stats`                 | Estatísticas de cache, disco, sessão e do último `SELECT`                                                                                           |
| `.read arquivo.sql`      | Executa os comandos de um arquivo (aninhamento limitado a 8 níveis)                                                                                 |
| `.help`                  | Lista os comandos                                                                                                                                   |
| `.exit` / `.quit`        | Encerra o programa                                                                                                                                  |

- Como a função `reiniciar_cache()` zera acertos e faltas a cada troca de tabela,então esses contadores **valem desde o último reinício**. Já as leituras físicas de página(`contador_leituras_disco`) nunca são zeradas e **representam o total da sessão**.

- As estatísticas de sessão mostram contadores de tipo de comando, linhas retornadas, tempo em `SELECT` e erros.

- Os dados do último `SELECT` referem-se ao: método (index scan/table scan), motivo do plano, linhas lidas/descartadas/emitidas, acertos e faltas de cache, leituras de disco e tempo.

---
## Como Executar

1. Clone o repositório com `git clone https://github.com/viniciusdev42/CraftDB`

2. Abra a pasta `CraftDB`

3. Crie a imagem Docker a partir do Dockerfile  por meio do comando `sudo docker build -t craft-db .` 

4. Execute o container Docker com o comando `sudo docker run --rm -v craftdb-data:/data craft-db` 
 
- O Docker executa só o arquivo `main.c`.

---
## Notas de Desenvolvimento

Este projeto foi desenvolvido com o auxílio dos seguintes modelos de IA Generativa:

1.**Anthropic Claude Sonnet 5.5**

2.**OpenAI ChatGPT 5.6 Luna**

3.**Google Gemini 3.5 Flash Lite**

A sua utilização foi voltada aos seguintes campos:

1.**Prototipação**

2.**Refatoração**

3.**Testes**

4.**Análise**

5.**Sugestões**

Durante a criação e desenvolvimento do arquivo `NOTES.md`,não foram utilizados nenhum desses modelos.

A razão da utilização de LLMs se deve ao **cronograma de entrega** do projeto.
