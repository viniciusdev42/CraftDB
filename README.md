# CraftDB

## Introdução

O **CraftDB** é um banco de dados desenvolvido em C a fim de compreender como páginas,árvores B+,parsers,executores e filtros funcionam a partir do baixo nível.

O intuito desse projeto não é desenvolver uma alternativa ao SQLite,mas sim criar algo simples capaz de ser entendido e executado por um sistema com especificações modestas.

---
## Descrição

O CraftDB é desenvolvido a partir de 5 módulos,cada um representando uma **funcionalidade implementada**.Cada implementação é feita a partir do módulo anterior.

---
### Módulo 1 - Página

Trata-se de um **sistema de armazenamento de páginas**,o qual é responsável por alocar bytes em unidades chamadas de páginas,as quais estão armazenadas de forma física no disco.

É o módulo de mais baixo nível,sendo a base para o desenvolvimento e o funcionamento dos módulos seguintes.

---
### Módulo 2 - Cache

Trata-se de um mecanismo de **cache**,o qual é responsável por acelerar as leituras realizadas pelo CraftDB às páginas.

Ele adota as políticas **STEAL** e **NO-FORCE**,junto do algoritmo **LRU**.Dessa forma,as páginas sujas podem ser gravadas em disco antes de um `COMMIT`.

---
### Módulo 3 - Árvore B+

Trata-se de uma estrutura de dados que armazena registros do tipo `int32`. Nela,um nó é uma página de 4KB,o qual armazena o tipo (`INTERNO(0) OU FOLHA(1)`),o número de chaves e um ponteiro para o próximo nó.

Na Árvore B+ o número de chaves por nó é 3. Escolheu-se esse valor para fins didáticos pois com ele é fácil observar as divisões de nó. Além disso,com uma ordem 3,cerca de 99% da página fica vazia ao inserir 20.000 chaves,o que mantém a Árvore B+ com uma altura de 10.

---
### Módulo 4 - Parser + Catálogo

Trata-se de um conjunto de estruturas usadas para processar **comandos SQL**. Esse módulo é composto por Tokenizer,Parser e Catálogo.

---
#### Tokenizer

O Tokenizer é o componente que lê o texto bruto caractere por caractere e o transforma em uma sequência de **tokens**. Ele ignora espaços em brancos (excessivos),quebras de linha e comentários,agrupando caracteres válidos de acordo com as **regras léxicas** do SQL. Se o `Tokenizer` encontrar um caractere inválido (que não pertence ao vocabulário do SQL),ele interrompe o processo de tokenização imediatamente e retorna um erro léxico.

---
#### Parser

O Parser é o componente que recebe a sequência linear de tokens geradas pelo Tokenizer e a analisa com base nas **regras gramaticais** do SQL. A sua função é garantir que a estrutura do comando siga as regras gramaticais e montar uma representação hierárquica chamada de **Árvore de Sintaxe Abstrata (AST)**.

Em uma AST,uma query pode ser representada da seguinte forma:

* **Nó Raiz:** `SELECT`
* **Projeção (Colunas):** `[id, nome]`
* **Origem (Tabela):** `[usuarios]`
* **Filtro (Condição):** Operador `>`
* **Operando Esquerdo:** Coluna `idade`
* **Operando Direito:** Literal `18`

Se você digitar algo estruturalmente incorreto, como `SELECT FROM usuarios WHERE;`, o parser identificará que a cláusula `SELECT` veio sem colunas ou que o operador `WHERE` está incompleto. Ele rejeita a consulta e gera um **erro de sintaxe**, indicando inclusive a linha ou posição aproximada do erro.

----
#### Catálogo

O Catálogo guarda os **metadados** do CraftDB: quais tabelas existem,quais colunas cada tabela possuí,o tipo de dado,o tamanho em bytes e a posição de cada coluna de acordo com o registro (página). Ele é a **ponte** entre o Parser e o Executor.

---
### Módulo 5 - Executor + Filtro

Coordena o fluxo de dados entre a camada de armazenamento (`Page,Cache`) e as camadas superiores (`Catalog`). Ele é composto por diversos submódulos,os quais atuam como **infraestrutura de suporte** para executar consultas de forma tipada.

#### Row

É a unidade de dados que serve como representação lógica de uma linha de uma tabela. Ela acessa os valores por meio da posição ou do identificador da coluna. Os nomes não são case-sensitive. O tipo definido no catálogo é preservado.

---
#### Query Validator

É o componente que recebe a `AST` do Parser,valida operadores e tipos e retorna uma `Consulta Validada`. Ele não altera o catálogo e nem acessa o disco,ele só serve pra validar e rejeitar consultas.

---
#### Expression Evaluator

É o componente que dá significado às expressões da `AST` do Parser. Ele recebe um nó,identifica o seu tipo e devolve um `Value`. Ele conhece o Row e utiliza a sua `API` pública.

---
#### Predicate Evaluator

É o componente que avalia expressões cujo resultado é verdadeiro ou falso. Ele reaproveita o Expression Evaluator para resolver colunas,literais e comparações. É um componente essencial para a filtragem das operações.

---
#### Query Result

É o componente utilizado para consumir o resultado de um `SELECT.` Ele decide o formato das consultas.

---
#### Table Scan

É o componente responsável pela varredura sequencial. Ele pecorre todos os registros armazenados e entrega as tuplas lógicas,seguindo o modelo iterador.

---
#### Query Executor

É o componente que executa um `SELECT` analisado pelo Parser e retorna um Query Result. É o componente que conecta todos os anteriores em um único fluxo ordenado.

---
#### Index Scan

É o componente que utiliza a Árvore B+ em vez do Table Scan. Ele é o responsável por descobrir quais predicados do `WHERE` podem virar limites de busca. Só as linhas que passam por uma reavaliação de `WHERE` completa são entregues.

---
#### Filter

É o componente que é responsável pela filtragem seguindo o modelo iterador. Ele recebe tuplas de um operador filho,avalia o predicado sobre cada um e entrega só as tuplas que satisfaçam determinadas condições.

---
#### Execution Plan

É o componente que decide como um `SELECT` será executado: por Table Scan ou Index Scan (B+).  Ele analisa o `WHERE`,calcula a estimativa de custos,escolhe o método (Table ou Index) e executa como um iterador.

---
## Autores

 1. **Vinicius da Silva e Silva**  

2. **Kawe Alexander Sampaio da Silva** 

---
## Como Executar

1. Clone o repositório com `git clone https://github.com/viniciusdev42/CraftDB`

2. Abra a pasta `CraftDB`

3. Crie a imagem Docker a partir do Dockerfile  por meio do comando `sudo docker build -t craft-db .` 

4. Execute o container Docker com o comando `sudo docker run --rm -v craftdb-data:/data craft-db` 
 
O Docker executa só o arquivo `main.c`.
#### Comandos Docker

```shell
# Constrói a imagem Docker
docker build -t craft-db .

# Roda o container
docker run --rm -it -v craftdb_data:/data craft-db

# Executa um script SQL (montado a partir do host)
docker run --rm -v craftdb_data:/data -v "$PWD":/sql:ro craft-db /sql/script.sql

# Executa um script SQL e entra em modo interativo
docker run --rm -it -v craftdb_data:/data -v "$PWD":/sql:ro craft-db -i /sql/script.sql
``` 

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
