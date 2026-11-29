# Módulo 1
## Introdução

O Módulo 1 se trata de um **sistema de armazenamento em páginas**,o qual é responsável por alocar os bytes para unidades chamadas de páginas,as quais são usadas pelos módulos superiores (parser,catálogo,executor) para realizarem operações mais abstratas.

O Módulo 1 inicialmente se tratava apenas páginas de 4KB,cabeçalhos de 16B e registros de 8B,possuindo somente funções de `ler_pagina()` e `escrever_pagina()`.No entanto,à medida em que requisitos como Persistência e Isolamento foram sendo solicitados,a complexidade do módulo tornou-se cada vez maior.

Essa seção chamada de Módulo 1 tem como objetivo discutir as funcionalidades implementadas e as decisões tomadas pela equipe,a fim de fornecer um pequeno **relatório** sobre o desenvolvimento do primeiro componente do projeto.

---
## Descrição

### Arquitetura Geral:

O sistema modela o arquivo `craft-db.dat` como um array de páginas de tamanho fixo.A página n sempre começa no byte `n * 4096` do arquivo.Dessa forma,é possível ter um acesso direto a qualquer página,usando apenas a **aritmética do endereço**.

Cada página tem 4096 bytes (4KB),os quais são divididos em:

1.**Cabeçalho**:Contém os primeiros 16 bytes,sendo reservados para os metadados.

2.**Registros**:É a área de 4080 bytes organizada em 510 slots de 8 bytes.

---
### Leitura e Escrita de Páginas:

Representam as duas funções centrais do sistema.Ambas calculam o offset da página (`n * TAMANHO_PAGINA`),posicionam o cursor do arquivo nesse ponto com `fseek`,e então transferem exatamente 4096 bytes com `fread`/`fwrite`.Não há necessidade de percorrer o arquivo, nem de manter índices auxiliares: a própria aritmética do offset *é* o índice.

``` c
 void ler_pagina(int n, unsigned char *buffer) {
    FILE *f = fopen(ARQUIVO_BD, "rb");
    if (f == NULL) {
        memset(buffer, 0, TAMANHO_PAGINA);
        return;
    }
    fseek(f, (long)n * TAMANHO_PAGINA, SEEK_SET);
    fread(buffer, 1, TAMANHO_PAGINA, f);
    fclose(f);
}

void escreve_pagina(int n, unsigned char *buffer) {
    FILE *f = fopen(ARQUIVO_BD, "r+b");
    if (f == NULL) {
        f = fopen(ARQUIVO_BD, "w+b");
    }
    fseek(f, (long)n * TAMANHO_PAGINA, SEEK_SET);
    fwrite(buffer, 1, TAMANHO_PAGINA, f);
    fclose(f);
}
```

A sua complexidade é de `O(1)` em relação ao número de páginas do banco,pois ler ou escrever na página 5 custa o mesmo do que escrever na página 5.000.000,pois `fseek` é uma operação de custo constante no sistema operacional.

---
### Persistência em Disco:

A operação de gravação em c passa por pelo menos duas camadas de buffer antes de chegar ao disco:o buffer da biblioteca padrão C (que está dentro do processo) e o cache de páginas do sistema operacional (que está fora do processo,mas ainda dentro da RAM).

```c
void escreve_pagina(int n, unsigned char *buffer) {
    FILE *f = fopen(ARQUIVO_BD, "r+b");
    if (f == NULL) {
        f = fopen(ARQUIVO_BD, "w+b");
    }
    fseek(f, (long)n * TAMANHO_PAGINA, SEEK_SET);
    fwrite(buffer, 1, TAMANHO_PAGINA, f);

    fflush(f);         /* Envia os dados do buffer da biblioteca C para o SO   */
    fsync(fileno(f));  /* Força o SO a gravar os dados fisicamente no disco    */

    fclose(f);
}
```
O `fwrite` apenas garante que os dados saíram do buffer do C.O `fflush` os empurra para o SO.Já o `fsync` é o único que força o SO a efetivamente gravá-los no disco físico,realizando um bloqueio até que isso aconteça.

Em termos de custo computacional,a `fsync` é a operação mais cara de toda a biblioteca pois envolve acesso físico ao disco.

---
### Validação do Buffer e do Número da Página:

Como o C não carrega a informação do tamanho junto com ponteiros,as funções de leitura e escrita passaram a receber explicitamente o tamanho do buffer e validá-lo em relação ao valor de 4KB,além de verificar se o ponteiro é `NULL`.

``` c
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

    FILE *f = fopen(ARQUIVO_BD, "rb");
    if (f == NULL) {
        fprintf(stderr, "Erro: nao foi possivel abrir '%s'\n", ARQUIVO_BD);
        return -1;
    }
    fseek(f, (long)n * TAMANHO_PAGINA, SEEK_SET);
    if (fread(buffer, 1, TAMANHO_PAGINA, f) != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: falha ao ler a pagina %d\n", n);
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

int escreve_pagina(int n, unsigned char *buffer, size_t tamanho_buffer) {
    if (buffer == NULL || tamanho_buffer != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: buffer invalido (deve ter exatamente %d bytes)\n", TAMANHO_PAGINA);
        return -1;
    }
    if (n < 0 || n >= total_paginas_alocadas()) {
        fprintf(stderr, "Erro: pagina %d nao foi alocada. Use aloca_pagina() antes de escrever.\n", n);
        return -1;
    }

    return escreve_pagina_bruta(n, buffer);
}
```

O número da página é validado contra o intervalo `[0,total_paginas_alocadas()]`,dessa forma rejeitando páginas com valores negativos ou que ainda não foram alocadas.

---
### Sincronização de Dados:

Extrai a lógica de `fflush` + `fsync` em uma função pública e independente, que pode ser chamada a qualquer momento — por exemplo, como um "ponto de checkpoint" após uma sequência de operações, sem depender de que cada `escreve_pagina` já sincronize individualmente.

``` c
int sincroniza_dados(void) {
    FILE *f = fopen(ARQUIVO_BD, "r+b");
    if (f == NULL) {
        fprintf(stderr, "Erro: nao foi possivel abrir '%s' para sincronizar\n", ARQUIVO_BD);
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
``` 

---
### Alocação de Página:

``` c
int total_paginas_alocadas(void) {
    return (int)(tamanho_arquivo() / TAMANHO_PAGINA);
}

int aloca_pagina(void) {
    int nova_pagina = total_paginas_alocadas();
    unsigned char pagina_vazia[TAMANHO_PAGINA];
    memset(pagina_vazia, 0, TAMANHO_PAGINA);

    if (escreve_pagina_bruta(nova_pagina, pagina_vazia) != 0) {
        return -1;
    }
    return nova_pagina;
}
```

A função `total_paginas_alocadas()` calcula quantas páginas já existem dividindo o tamanho atual do arquivo (o qual é obtido com `fseek` + `ftell()`) por 4096.

A função `aloca_pagina()` usa esse valor para saber qual é o próximo número da página livre,escreve uma página zerada exatamente nessa posição (o que estende o arquivo) e devolve esse número.

A função `escreve_pagina()` exige que a página já esteja alocada,porém a função `aloca_pagina()` precisa escrever a nova página quando ela ainda não está alocada.Para resolver isso,foi necessário criar uma função chamada `escreve_pagina_buffer`,a qual faz a escrita sem fazer essa verificação.

``` c
int escreve_pagina(int n, unsigned char *buffer, size_t tamanho_buffer) {
    if (buffer == NULL || tamanho_buffer != TAMANHO_PAGINA) {
        fprintf(stderr, "Erro: buffer invalido (deve ter exatamente %d bytes)\n", TAMANHO_PAGINA);
        return -1;
    }
    if (n < 0 || n >= total_paginas_alocadas()) {
        fprintf(stderr, "Erro: pagina %d nao foi alocada. Use aloca_pagina() antes de escrever.\n", n);
        return -1;
    }

    return escreve_pagina_buffer(n, buffer);
```

---
### Isolamento entre Páginas:

Cada operação de leitura ou escrita passou a adquirir, via `fcntl(F_SETLKW)`, uma trava (`struct flock`) restrita exatamente ao **intervalo de bytes** da página envolvida (`[n*4096, n*4096+4095]`), liberando-a logo em seguida.Como a trava cobre só esse intervalo, uma escrita na página 7 nunca disputa, nem pode se sobrepor a, nenhuma trava relativa à página 8.

``` c
static int trava_pagina(FILE *f, int n, short tipo_trava) {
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
```

De todas as funcionalidades,esta foi **a mais difícil de ser implementada**,não pela quantidade de código (já que possuí poucas linhas),mas pela natureza do problema,pois é a única funcionalidade cuja correção depende da *ordem de execução entre processos diferentes*,e não apenas da lógica sequencial dentro de uma única chamada. Além disso, travas POSIX via `fcntl` têm uma armadilha conhecida:elas são associadas ao par (processo, arquivo), não ao descritor específico, de modo que fechar *qualquer* descritor daquele arquivo no processo libera *todas* as travas que o processo detém sobre ele. Isso obrigou a manter rigorosamente o padrão "abrir → travar → operar → destravar → fechar" em uma única sequência ininterrupta, sem descritores duplicados abertos ao mesmo tempo. A correção também não é visualmente óbvia ao rodar o programa normalmente: um erro sutil no cálculo do intervalo da trava poderia deixar duas páginas se sobrepondo sem que isso gerasse nenhum sintoma evidente — por isso a verificação, nesse caso, exigiu inspecionar os bytes crus do arquivo (com `dd`/`od`), e não apenas confiar na saída do programa.

---
### Serialização e Desserialização:

Até esta etapa, um registro era tratado apenas como 8 bytes crus e opacos. Foi introduzido o tipo `Registro` (`id` + `valor`, dois inteiros de 4 bytes), junto com funções que convertem esse `struct` para exatamente 8 bytes em **little-endian** — e vice-versa — usando deslocamento de bits (`& 0xFF`, `>> 8`, `>> 16`, `>> 24`) byte a byte, em vez de depender de `memcpy` direto do `struct` ou de macros de endianness do sistema.

``` c
static void serializa_uint32_le(uint32_t valor, unsigned char *destino) {
    destino[0] = (unsigned char)(valor & 0xFF);
    destino[1] = (unsigned char)((valor >> 8) & 0xFF);
    destino[2] = (unsigned char)((valor >> 16) & 0xFF);
    destino[3] = (unsigned char)((valor >> 24) & 0xFF);
}

static uint32_t desserializa_uint32_le(const unsigned char *origem) {
    return   (uint32_t)origem[0]
           | ((uint32_t)origem[1] << 8)
           | ((uint32_t)origem[2] << 16)
           | ((uint32_t)origem[3] << 24);
}
```

O `hexdump` é a forma de representar os dados binários (como arquivos,blocos de memória) em formato hexadecimal,sendo acompanhada por um texto `ASCII`.

Em vez de exibir dados brutos de forma ininteligível, o hexdump divide o conteúdo em linhas que mostram:

O endereço do byte inicial (offset).

Os valores dos bytes em hexadecimal (cada byte de 00 a FF).

A representação em caracteres imprimíveis correspondentes à direita.

A relação entre o hexdump e a serialização e desserialização está na inspeção e no entendimento dos dados brutos.Como a serialização resulta em um fluxo de bytes, o hexdump serve como uma ferramenta de diagnóstico essencial.

Ao rodar o comando `hexdump -C -s 8192 -n craft-db.dat` é possível observar os seguintes dados:

``` Shell
00002000  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
00002010  01 02 03 04 05 06 07 08  00 00 00 00 00 00 00 00  |................|
00002020
```
O valor `00002000` representa **8192** em hexadecimal,sendo o começo da página 2.Já o valor `00002010` representa o byte **8208**.

---
## Suíte de Testes

Encontra-se em `test/page`.

Nele há um arquivo `page_test.c`,o qual depende de `page.c`. 

Para executar o `page_test.c`,coloque-o junto de `page.c` em um diretório separado.Para compilar e executar os arquivos,rode o seguinte comando:

``` Shell
gcc page_test.c -o page_test 
```

Cada funcionalidade ganhou uma função de teste dedicada (alocação, validação, leitura/escrita, isolamento, serialização, sincronização, persistência), usando uma pequena infraestrutura própria (`verifica`/`VERIFICA`) que registra sucesso ou falha sem interromper a execução dos demais testes.

A maior parte dos testes é direta,tratando-se de configurar um estado,chamar a função,comparar o resultado esperado.
 
O teste de **persistência**, porém, teve uma complexidade própria:para provar de verdade que os dados sobrevivem ao fim da execução (e não apenas "parecem" persistir porque o mesmo processo ainda está de pé), foi necessário lançar, via `popen`, um **processo filho genuinamente novo**,o qual não possuí nenhum estado em memória herdado,relendo o arquivo do zero e devolvendo o resultado ao processo pai. Esse é o único teste do projeto cuja validação depende de orquestrar múltiplos processos, e não apenas de chamar funções dentro do mesmo programa.

---
## Conclusões

A complexidade **não cresceu de forma computacional**:todas as operações continuam O(1),porque o modelo de páginas de tamanho fixo com acesso por offset é, por construção, um modelo de custo constante. O que cresceu foi a complexidade **de raciocínio**:cada nova funcionalidade não adicionou apenas código, mas uma nova *garantia* que o restante do sistema passou a poder assumir como verdadeira — que o buffer tem o tamanho certo, que a página existe, que os dados realmente chegaram ao disco, que duas escritas concorrentes não se pisam, que o formato em disco não depende da máquina que o escreveu.

Essa progressão espelha, em miniatura, como sistemas de armazenamento reais evoluem,indo de um mecanismo bruto de leitura/escrita, para uma camada com validação defensiva, depois para uma camada com garantias de durabilidade, depois para gerenciamento de espaço (alocação), depois para segurança sob concorrência, e só então para um formato de dados portátil e testável.

---
# Módulo 2

## Introdução

O Módulo 2 implementa um cache seguindo as políticas **STEAL** e **NO-FORCE**.A sua principal função é acelerar as leituras realizadas pelo CraftDB aos frames das páginas do Módulo 1.

Inicialmente,o Módulo 2 só implementou a estrutura de frames e cache de páginas adotando as políticas STEAL e NO-FORCE.

Durante o desenvolvimento do Módulo foram definidos 4 frames,a fim de validar a função `_expulsa()`.

A decisão de seguir as políticas STEAL e NO-FORCE foi tomada a fim de garantir que o cache possa gravar as páginas sujas no disco antes de um `COMMIT`,o qual pode gravá-las **posteriormente**

---
## Descrição

### Visão Geral

O Módulo 2 adota três políticas:

1. Política de Substituição LRU (**Least Recently Used**):É usada para escolher as páginas candidatas à expulsão

2. Política STEAL:É usada para expulsar páginas sujas desde que elas estejam gravadas no disco antes da expulsão
 
3. Política NO-FORCE:É usada para evitar a gravação obrigatória de uma página no momento da expulsão.

Isso permite que o Módulo controle o número de fixações de cada página,o estado de sujeira,a quantidade de acertos e erros de cache e o momento lógico do seu último uso.

O Módulo implementa um `Buffer Pool` com capacidade configurável em tempo de compilação.O arquivo `cache.c` implementou uma capacidade de 4 frames a fim de testar a política LRU.

---
#### Frames

``` c
typedef struct {
    int pagina;                           
    unsigned char dados[TAMANHO_PAGINA];   
    int fixacoes;                        
    int suja;                           
    long ultimo_uso;                    
} Frame;
```

Cada página ocupa um frame. 

Eles são responsáveis por armazenar os dados temporariamente de acordo com o número da página,o contador de fixações,o indicador de página suja e o timestamp lógico do último uso.

---
#### Cache de Páginas

``` c
typedef struct {
    Frame frames[NUM_FRAMES];
    int capacidade;   
    int uso;          
    long relogio;      
    long acertos;      
    long faltas;      
} CachePaginas;
```

É a estrutura do cache.

Ela armazena um array de frames disponíveis para armazenar páginas,a quantidade máxima de páginas que podem permanecer residentes,a quantidade atual de frames ocupados,a quantidade de acertos e erros,e o contador lógico usado pelo LRU.

---
#### Gravação de Página Suja

``` c
int descarrega(int n) {
    inicializa_cache();
    int idx = busca_frame(n);
    if (idx == -1) {
        return 0; 
    }
    if (!cache.frames[idx].suja) {
        return 0; 
    }

    if (escreve_pagina(n, cache.frames[idx].dados, TAMANHO_PAGINA) != 0) {
        fprintf(stderr, "Erro: falha ao descarregar a pagina %d para o disco\n", n);
        return -1;
    }

    cache.frames[idx].suja = 0;
    return 0;
}
```

Grava o frame que está na página suja `n`.

Após a escrita a página deixa de estar suja.

---
#### Pin

``` c
unsigned char *fixa(int n) {
    inicializa_cache();

    if (n < 0 || n >= total_paginas_alocadas()) {
        fprintf(stderr, "Erro: tentativa de fixar pagina invalida (%d)\n", n);
        return NULL;
    }

    int idx = busca_frame(n);
    if (idx != -1) {
        // ACERTO: a pagina ja esta em cache -> devolve a mesma referencia
        cache.acertos++;
        cache.frames[idx].fixacoes++;
        cache.frames[idx].ultimo_uso = ++cache.relogio;
        return cache.frames[idx].dados;
    }

    cache.faltas++;

    if (cache.uso >= cache.capacidade) {
        idx = _expulsa();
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
```

Fixa a página `n` no cache e retorna um ponteiro para o seu buffer de 4KB.

Caso a página esteja em algum frame,o contador de fixações é incrementado e a mesma referência é retornada a essa página,em vez de uma cópia nova.

Caso um frame que esteja sendo procurado não seja encontrado,ele é liberado de acordo com as políticas STEAL e NO-FORCE.

---
#### Unpin

``` c
int solta(int n, int suja) {
    inicializa_cache();

    int idx = busca_frame(n);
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
        cache.frames[idx].suja = 1;
    }
    return 0;
}

```

Decrementa o contador de fixações.

---
#### LRU

``` c
static int _expulsa(void) {
    int idx_vitima = -1;
    long menor_uso = 0;

    for (int i = 0; i < cache.capacidade; i++) {
        if (cache.frames[i].pagina == -1) {
            continue; 
        }
        if (cache.frames[i].fixacoes > 0) {
            continue; 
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

    if (cache.frames[idx_vitima].suja) {
        if (descarrega(cache.frames[idx_vitima].pagina) != 0) {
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
```

Escolha o frame sem fixações,cuja página foi usada há mais tempo.

Caso a página esteja suja,ela é gravada em disco por meio da função `descarrega()` antes do frame ser liberado,seguindo a política STEAL.

Dentre todas as funcionalidades,esta envolve a decisão mais difícil,a qual se refere à durabilidade do CraftDB.

Uma página fixada não pode ser processada por essa função devido ao bloco `if (cache.frames[i].fixacoes > 0){ continue;}`. Além disso,a política STEAL não lida com erros de E/S que podem ocasionar em falhas de gravação. Sendo assim,o bloco de código `if(descarrega(cache.frames[idx_vitima].pagina) != 0)` aborta a expulsão e retorna -1. Essa decisão favorece a durabilidade,mas prejudica a disponibilidade pois se as páginas sujas não podem ser gravadas em caso de falha de disco,o cache pode ficar temporariamente incapaz de atender novas fixações.

---
### Suíte de Testes

Localiza-se em tests/cache`.Nela,temos três arquivos de teste:

O `cache_test1.c` testa a capacidade do cache com 4 frames,verificando se múltiplas leituras de uma mesma página resultam em uma única leitura fixa no disco.Nele,a primeira leitura deve resultar em um cache miss e disparar exatamente uma leitura no disco,com as seguintes leituras resultando em cache hits,sem tocar o disco e devolvendo sempre a mesma referência.

O `cache_test2.c` testa o cache com a capacidade reduzida de 3 frames.Ele verifica se ao tocar 4 páginas distintas com um cache de apenas 3 frames,a página que for expulsa será exatamente a usada menos recentemente (LRU),em vez da primeira que entrou (FIFO).

O `cache_test3.c` verifica que uma alteração realizada em uma página após esta ter sido expulsa permanece persistida quando o banco é reaberto em outro processo do sistema operacional.O seu binário possuí dois modos e deve ser executado duas vezes,como dois processos distintos:processo A,que cria o banco,altera uma página,força sua expulsão do cache e encerra;processo B,que abre o mesmo arquivo de banco do zero e confirma que a alteração realizada pelo processo A está lá.

Para executá-los,junte-os ao arquivo `cache.c` em um diretório separado e execute o script `cache_test.sh`.

O `CacheTest.sh` é um arquivo de Shell Script que só pode ser executado em ambientes Linux.Para executá-lo rode o seguinte comando: ` bash cache_test.sh`.

---
### Conclusões

O cache é uma importante etapa no desenvolvimento de um SGBD,pois ele permite que bancos de dados possam acessar arquivos com muito mais eficiência.Ao desenvolver esse módulo foi necessário seguir as políticas STEAL e NO-FORCE,além do LRU.Se não fosse por essas especificações o banco poderia gravar em disco páginas sujas de transações que ainda não realizaram o COMMIT (STEAL) ou não ser capaz de gravar as páginas alteradas por uma transação em um COMMIT (NO-FORCE).Além disso,em caso de cache cheio,usar FIFO em vez de LRU significaria que um cache hit não alteraria a fila,ao contrário do LRU onde cada cache hit devolveria a página para o fim da fila.

---
# Módulo 3

## Introdução

O Módulo 3 se trata da implementação de uma `Árvore B+` no CraftDB. Essa estrutura é utilizada com o intuito de **indexação**,acelerando a recuperação de dados armazenados no HDD/SSD e minimizando o número de operações de leitura e escrita (I/O).

---
## Descrição

### Visão Geral

A Árvore B+ guarda dezenas ou centenas de chaves e ponteiros por nó,o que permite alcançar qualquer dado em poucos saltos,mesmo que haja uma tabela com milhões de registros.

Os bancos de dados utilizam a Árvore B+ em buscas por igualdade (`WHERE`) e por intervalo (`BETWEEN`).

Em uma busca que usa o `WHERE`,o banco começa na raiz e navega pelos nós internos comparando valores até chegar ao nó folha correto. Já que a árvore é balanceada,todas as folhas estão na mesma profundidade,o que garante um tempo de busca extremamente rápido(O(Log (N))).

Em uma busca que usa o `BETWEEN`,o banco faz a busca inicial a fim de encontrar o primeiro registro que corresponda ao valor no nó folha. Em seguida,o banco segue os ponteiros horizontais que ligam as folhas vizinhas,em vez de subir de volta pela árvore.

À medida em que registros são inseridos e deletados,a Árvore B+ se auto-balanceia,garantindo que o desempenho do banco não se degrade com o crescimento dos dados.

---
#### Nó

O cabeçalho de um nó é composto por 16 bytes. 

| Bytes   | Campos       | Descrição                                         |
| ------- | ------------ | ------------------------------------------------- |
| 0 - 3   | `tipo`       | `NO_INTERNO` (0) ou `NO_FOLHA` (1)                |
| 4 - 7   | `num_chaves` | Quantidade de chaves/registros em uso             |
| 8 - 11  | `proxima`    | Folha: próima folha (ou -1); interno: não é usado |
| 12 - 15 | reservado    | Livre                                             |

Existem dois tipos de nós:

1. Nós **Internos**: Armazenam apenas chaves e ponteiros para outros nós. Não guardam os dados reais. A sua única função é guiar a busca de forma eficiente.
2. Nós **Folhas**: Ficam todos no nível mais baixo da árvore. Armazenam todas as chaves de busca junto com os ponteiros para os registros de dados. São interligados sequencialmente por ponteiros.

Cada nó no CraftDB armazena até 3 registros (chaves). Com esse valor,cerca de 99% de cada página permanece vazia.

```c
typedef struct {
    int32_t  tipo;
    int32_t  num_chaves;
    int32_t  proxima;
    int32_t  chaves[MAX_CHAVES + 1];     // só internos
    int32_t  filhos[MAX_CHAVES + 2];     // só internos
    Registro registros[MAX_CHAVES + 1];  // só folhas
} No;
```

---
#### Inserção

É uma função **recursiva**,a qual retorna que um nó foi inserido com sucesso,se houve duplicação,divisão ou um erro.

``` c
static int inserir_registro(int pagina, const Registro *reg, int32_t *chave_promovida, int *nova_pagina) {
    No no;
    if (le_no(pagina, &no) != 0) return INSERE_ERRO;

    if (no.tipo == NO_FOLHA) {
        int pos = 0;
        while (pos < no.num_chaves && no.registros[pos].id < reg->id) {
            pos++;
        }
        if (pos < no.num_chaves && no.registros[pos].id == reg->id) {
            return INSERE_DUPLICADO;
        }

        for (int i = no.num_chaves; i > pos; i--) {
            no.registros[i] = no.registros[i - 1];
        }
        no.registros[pos] = *reg;
        no.num_chaves++;

        if (no.num_chaves <= MAX_CHAVES) {
            return (grava_no(pagina, &no) == 0) ? INSERE_OK : INSERE_ERRO;
        }
        return dividir_folha(pagina, &no, chave_promovida, nova_pagina);
    }

    /* No interno: desce para o filho adequado */
    int i = indice_filho(&no, reg->id);
    int32_t chave_filho;
    int pagina_filho;
    int r = inserir_registro(no.filhos[i], reg, &chave_filho, &pagina_filho);
    if (r != INSERE_DIVIDIU) {
        return r;
    }

    /* O filho dividiu: insere a chave de roteamento e o novo ponteiro aqui */
    for (int j = no.num_chaves; j > i; j--) {
        no.chaves[j] = no.chaves[j - 1];
    }
    for (int j = no.num_chaves + 1; j > i + 1; j--) {
        no.filhos[j] = no.filhos[j - 1];
    }
    no.chaves[i]     = chave_filho;
    no.filhos[i + 1] = pagina_filho;
    no.num_chaves++;

    if (no.num_chaves <= MAX_CHAVES) {
        return (grava_no(pagina, &no) == 0) ? INSERE_OK : INSERE_ERRO;
    }
    return dividir_interno(pagina, &no, chave_promovida, nova_pagina);
}
```

Essa foi a funcionalidade mais complexa de se implementar devido aos seguintes fatores:

1. **Aritmética dos índices em vetores com tamanhos diferentes**: Em um nó interno com n chaves existem n+1 filhos. Quando se insere uma chave de um filho dividido,as chaves são deslocadas com base no `num_chaves` e os filhos com base no `num_chaves` + 1,com a nova chave ficando em `chaves[i]`,enquanto o novo ponteiro vai para `filhos[i+1]`,em vez de `i+1`. Caso ocorra um erro no cálculo do índice (i+1),a árvore é corrompida silenciosamente,sem causar um travamento no programa.
2. **Divisão do nó interno**: É o que mais exige raciocínio,pois envolve escolher o índice que sobe (`meio = total/2`),calcular o número de chaves e o número de filhos que vão para a direita (`total = meio -1`) e garantir que as entradas restantes no nó esquerdo sejam ignoradas pela serialização.
3. **Recursão com múltiplos retornos**: A função retorna `OK,DUPLICADO,ERRO` ou `DIVIDIU`,porém essa propagação só funciona se cada nível tratar corretamente cada caso.

---
#### Busca

Busca uma chave na árvore,descendo da raiz até a folha. Retorna 0 se encontrou,1 se a chave existe,ou -1 em caso de erro.


``` c
int buscar_valor(int32_t chave, Registro *saida) {
    int pagina = le_raiz();
    if (pagina < 0) return -1;

    No no;
    for (;;) {
        if (le_no(pagina, &no) != 0) return -1;
        if (no.tipo == NO_FOLHA) break;
        pagina = no.filhos[indice_filho(&no, chave)];
    }

    for (int i = 0; i < no.num_chaves; i++) {
        if (no.registros[i].id == chave) {
            if (saida != NULL) *saida = no.registros[i];
            return 0;
        }
    }
    return 1;
}
```

---
#### Divisão

A divisão ocorre quando um nó possuí um número de chaves maior do que o permitido. Existem dois tipos: a divisão de folha e a de nó interno.

##### Divisão de Folha

A folha original fica com os dois primeiros registros. Uma nova folha recebe os dois últimos registros e é encadeada logo após a original.

Retorna `INSERE_DIVIDIU` em caso de sucesso ou `INSERE_ERRO`.

``` c
int dividir_folha(int pagina, No *no, int32_t *chave_promovida, int *nova_pagina) {
    int nova = aloca_pagina();
    if (nova < 0) return INSERE_ERRO;

    int total = no->num_chaves;          
    int meio  = (total + 1) / 2;         

    No dir;
    memset(&dir, 0, sizeof(dir));
    dir.tipo       = NO_FOLHA;
    dir.num_chaves = total - meio;
    for (int i = 0; i < dir.num_chaves; i++) {
        dir.registros[i] = no->registros[meio + i];
    }

    dir.proxima = no->proxima;           
    no->proxima = nova;
    no->num_chaves = meio;

    if (grava_no(pagina, no) != 0) return INSERE_ERRO;
    if (grava_no(nova, &dir) != 0) return INSERE_ERRO;

    *chave_promovida = dir.registros[0].id;
    *nova_pagina = nova;
    return INSERE_DIVIDIU;
}
```

---
##### Divisão de Interno

O nó original fica com as duas primeiras chaves. A terceira chave sobe para o nó pai. A quarta chave vai para um novo nó.

Retorna `INSERE_DIVIDIU` em caso de sucesso ou `INSERE_ERRO`.

``` c
int dividir_interno(int pagina, No *no, int32_t *chave_promovida, int *nova_pagina) {
    int nova = aloca_pagina();
    if (nova < 0) return INSERE_ERRO;

    int total = no->num_chaves;         
    int meio  = total / 2;               

    No dir;
    memset(&dir, 0, sizeof(dir));
    dir.tipo       = NO_INTERNO;
    dir.proxima    = SEM_PAGINA;
    dir.num_chaves = total - meio - 1;
    for (int i = 0; i < dir.num_chaves; i++) {
        dir.chaves[i] = no->chaves[meio + 1 + i];
    }
    for (int i = 0; i <= dir.num_chaves; i++) {
        dir.filhos[i] = no->filhos[meio + 1 + i];
    }

    *chave_promovida = no->chaves[meio];
    no->num_chaves = meio;

    if (grava_no(pagina, no) != 0) return INSERE_ERRO;
    if (grava_no(nova, &dir) != 0) return INSERE_ERRO;

    *nova_pagina = nova;
    return INSERE_DIVIDIU;
}
```

---
### Observações

1. A ordem 3 com páginas de 4KB **limita o uso de cada página**. Se a árvore possuir 20.000 chaves,a sua altura será de 10. Se houver 1 milhão,a estimativa é de 12 níveis. Se a ordem fosse de 255,a altura seria de apenas 3 níveis mesmo com 20.000 chaves.
2. Falta **atomicidade nas divisões**: Uma divisão grava esquerda → direita → pai (→ raiz → meta). Uma falha entre as gravações deixa a árvore inconsistente (folha nova existe, mas o pai não aponta para ela,gerando registros inalcançáveis por busca). Só o Log (WAL) pode resolver.
3. Falta **remoção e atualização**: No momento não há `DELETE` ou `UPDATE`. Se uma chave existente for inserida,um erro de duplicidade será retornado.
4. Tipagem **limitada**: Só há chaves `int32`. Falta suporte a chaves de texto,composta ou duplicadas.
5. Páginas alocadas **serão perdidas em caso de erro**: Se `grava_no` falha depois de `aloca_pagina`,a página fica vazia.
6. Não há **verificação de layout** em tempo de compilação: Se `MAX_CHAVES` for aumentado demais,os nó passam de 4KB sem houver aviso. Falta `static_assert` que limite as chaves em nó internos e folhas.
7. Falta **concorrência**: A árvore não é thread-safe e nem possuí locks.

---
### Suite de Testes

Encontra-se no diretório `tests/index`. Ele inclui o arquivo `b_plus_test.c`,o qual depende de `b_plus_tree.c`. Para que o arquivo seja executado,é preciso juntá-lo ao arquivo da B+ em um diretório separado.

Os testes são executados dentro de um diretório **temporário**,logo o `craft-db.dat` não é tocado.

A auditoria pecorre a árvore inteira a partir de sua raiz.Ela verifica:

1. O tipo e o número de chaves válidos no disco

2. As chaves estritamente crescentes dentro de cada nó

3. Se cada chave de uma subárvore respeita os separadores do pai

4. Se todas as folhas estão na mesma profundidade

5. A ocupação mínima (folha não raiz >= 2 chaves; interno >= 1 chave)

6. Se nenhuma página foi visitada duas vezes (sem ciclos/compartilhamento)

7. Se a lista encadeada das folhas é igual a ordem de travessia em profundidade

8. Se nenhuma página foi "vazada": total = 1 (meta) + folhas + internos

Para executar o `b_plus_test.c` rode o seguinte comando:

``` Shell
gcc b_plus_test.c -o b_plus_test
```

---
### Conclusões

A Árvore B+ é uma estrutura de dados persistente e integrada ao chave que funciona como índice de chave primária para inserções e buscas.

É possível utilizá-la para realizar buscas por igualdade,inserções em ordem e persistência. Há dois modos possíveis de uso:

1. **Índice agrupado**: O `Registro` é a própria linha. Esse modo serve como armazenamento de tabela com duas colunas.
2. **Índice não agrupado** : Usa o `id` como chave indexada e o `valor` como identificador (posição da linha). 

No entanto,o Módulo 3 ainda não está pronto para ser usado como índice geral devido a ausência de recursos de remoção,atualização,varredura por faixa e recuperação após falhas.

Para que seja um índice completo são necessárias as seguintes funcionalidades:

1. **Iterador de faixa**: Habilita `BETWEEN,<,>,ORDER BY`
2. **Atualização de valor**: Habilita `UPDATE`
3. **Remoção com fusão e redistribuição**: Habilita `DELETE`
4. **Chaves duplicadas e compostas**
5. **Atomicidade de divisões**

---
# Módulo 4

## Introdução

O Módulo 4 se trata de um conjunto de arquivos responsáveis por receber comandos SQL e convertê-los em instruções para o CraftDB.

Em bancos de dados relacionais,o processamento de uma consulta passa por diversas etapas até encontrar os dados no disco. Os componentes tokenizador,parser e catálogo são responsáveis por atuar nesse pipeline.

## Visão Geral

### Tokenizador

O tokenizador é o componente que recebe um texto SQL e o converte em uma sequência de **tokens**. Ele ignora espaços em brancos,quebras de linhas e comentários,transformando um texto contínuo em uma sequência estruturada de palavra-chave,identificadores,operadores e literais.

``` sql
CREATE TABLE alunos (id INT, nome CHAR);
INSERT INTO alunos VALUES (1, 'Ana');
SELECT * FROM alunos WHERE id >= 1 AND nome <> 'Bia';
```

Os tokens upper-case são palavras-chaves. Os tokens lower-case são identificadores. Os tokens `>`,`<` e  `=` são operadores. O token `1` é um literal numérico. O token `;` é um delimitador.

Em `tokenizer.c` os tokens estão em um `enum` chamado `TipoToken`,o qual lista todas as categorias de tokens.

``` c
typedef enum {
    /* Palavras reservadas (comandos) */
    TOKEN_CREATE,
    TOKEN_TABLE,
    TOKEN_INSERT,
    TOKEN_INTO,
    TOKEN_VALUES,
    TOKEN_SELECT,
    TOKEN_FROM,
    TOKEN_WHERE,
    TOKEN_AND,

    /* Tipos de dados */
    TOKEN_INT,
    TOKEN_CHAR,

    /* Literais e identificadores */
    TOKEN_IDENTACAO,
    TOKEN_NUMERO,
    TOKEN_STRING,

    /* Separadores e símbolos */
    TOKEN_ESPACO,
    TOKEN_ABRE_PARENTESE,
    TOKEN_FECHA_PARENTESE,
    TOKEN_VIRGULA,
    TOKEN_PONTO_VIRGULA,
    TOKEN_ASTERISCO,

    /* Operadores de comparação (usados no WHERE) */
    TOKEN_IGUAL,
    TOKEN_DIFERENTE,
    TOKEN_MENOR,
    TOKEN_MENOR_IGUAL,
    TOKEN_MAIOR,
    TOKEN_MAIOR_IGUAL,

    /* Controle */
    TOKEN_NAO_SUPORTADO,   /* JOIN, ORDER, BY, GROUP, COUNT, OR, ...      */
    TOKEN_FIM,             /* final de texto                              */
    TOKEN_ERRO             /* caractere/lexema invalido                   */
} TipoToken;
```

Cada token é representado por uma `struct`,que guarda tipo,lexema,linha e coluna.

``` c
typedef struct {
    TipoToken tipo;
    char      lexema[MAX_LEXEMA];
    int       linha;
    int       coluna;
} Token;
``` 

O tokenizador também é representado por uma `struct`,que guarda o texto de entrada e a posição atual.

``` c
typedef struct {
    const char *src;     //  texto de entrada 
    size_t      posicao;  //  posicao atual 
    int         linha;
    int         coluna;
} Tokenizador;
```

Os tokens são devolvidos exatamente na ordem em que aparecem no texto,cada um com uma linha e coluna de origem. Isso é feito porque no SQL a ordem muda o significado. Um comando `INSERT INTO ... VALUES` não é o mesmo que `VALUES ... INSERT INTO`. Sendo assim,o tokenizador garante que a sequência de saída seja fiél a sequência de entrada,pois o parser deve validá-la depois.

Cada palavra reservada é representada por uma `struct`,que armazena a palavra e o tipo de token. As palavras reservadas são `CREATE,INSERT,INSERT,SELECT,FROM,WHERE,AND,INT e CHAR`

``` c
typedef struct {
    const char *palavra;
    TipoToken   tipo;
} Reservada;
```

``` c
static const Reservada RESERVADAS[] = {
    /* suportadas */
    { "CREATE", TOKEN_CREATE }, { "TABLE",  TOKEN_TABLE  },
    { "INSERT", TOKEN_INSERT }, { "INTO",   TOKEN_INTO   },
    { "VALUES", TOKEN_VALUES }, { "SELECT", TOKEN_SELECT },
    { "FROM",   TOKEN_FROM   }, { "WHERE",  TOKEN_WHERE  },
    { "AND",    TOKEN_AND    },
    { "INT",    TOKEN_INT    }, { "CHAR",   TOKEN_CHAR   },

    /* fora do escopo: OR, juncao, ORDER BY, agregacao, GROUP BY */
    { "OR",     TOKEN_NAO_SUPORTADO },
    { "JOIN",   TOKEN_NAO_SUPORTADO }, { "INNER",  TOKEN_NAO_SUPORTADO },
    { "LEFT",   TOKEN_NAO_SUPORTADO }, { "RIGHT",  TOKEN_NAO_SUPORTADO },
    { "ON",     TOKEN_NAO_SUPORTADO },
    { "ORDER",  TOKEN_NAO_SUPORTADO }, { "BY",     TOKEN_NAO_SUPORTADO },
    { "GROUP",  TOKEN_NAO_SUPORTADO }, { "HAVING", TOKEN_NAO_SUPORTADO },
    { "COUNT",  TOKEN_NAO_SUPORTADO }, { "SUM",    TOKEN_NAO_SUPORTADO },
    { "AVG",    TOKEN_NAO_SUPORTADO }, { "MIN",    TOKEN_NAO_SUPORTADO },
    { "MAX",    TOKEN_NAO_SUPORTADO },
};
```

As palavras reservadas possuem prioridade sobre os identificadores. O código consulta primeiro a tabela `RESERVADAS` e caso a palavra não esteja lá,ela é classificada como um `TOKEN_NAO_SUPORTADO`.

O tokenizador é responsável por devolver o próximo token que aparece na ordem do texto. Isso é feito por meio da função `proximo_token()`.

``` c
Token proximo_token(Tokenizador *t)
{
    Token token;
    size_t n = 0;
    int caractere;

    memset(&token, 0, sizeof token);
    token.linha  = t->linha;
    token.coluna = t->coluna;
    caractere = olhar(t);

    /* 1. Final de texto */
    if (caractere == '\0') {
        token.tipo = TOKEN_FIM;
        return token;
    }

    /* 2. Espaco (espaco, tab, \n, \r) - uma sequencia vira um token */
    if (isspace(caractere)) {
        while (isspace(olhar(t)))
            avancar(t);
        token.tipo = TOKEN_ESPACO;
        strcpy(token.lexema, " ");
        return token;
    }

    /* 3. Simbolos de um caractere */
    switch (caractere) {
        case '(': token.tipo = TOKEN_ABRE_PARENTESE;   break;
        case ')': token.tipo = TOKEN_FECHA_PARENTESE;  break;
        case ',': token.tipo = TOKEN_VIRGULA;          break;
        case ';': token.tipo = TOKEN_PONTO_VIRGULA;    break;
        case '*': token.tipo = TOKEN_ASTERISCO;        break;
        case '=': token.tipo = TOKEN_IGUAL;            break;
        default:  break;
    }
    if (caractere == '(' || caractere == ')' || caractere == ',' || caractere == ';' ||
        caractere == '*' || caractere == '=') {
        adicionar_caractere(&token, &n, avancar(t));
        return token;
    }

    /* 4. Operadores de 1 ou 2 caracteres: < <= <> > >= != */
    if (caractere == '<' || caractere == '>' || caractere == '!') {
        adicionar_caractere(&token, &n, avancar(t));
        int proximo = olhar(t);

        if (caractere == '<') {
            if (proximo == '=')      { adicionar_caractere(&token, &n, avancar(t)); token.tipo = TOKEN_MENOR_IGUAL; }
            else if (proximo == '>') { adicionar_caractere(&token, &n, avancar(t)); token.tipo = TOKEN_DIFERENTE;   }
            else                  { token.tipo = TOKEN_MENOR; }
        } else if (caractere == '>') {
            if (proximo == '=')      { adicionar_caractere(&token, &n, avancar(t)); token.tipo = TOKEN_MAIOR_IGUAL; }
            else                  { token.tipo = TOKEN_MAIOR; }
        } else { /* '!' so e valido como "!=" */
            if (proximo == '=')      { adicionar_caractere(&token, &n, avancar(t)); token.tipo = TOKEN_DIFERENTE; }
            else                  { token.tipo = TOKEN_ERRO; }
        }
        return token;
    }

    /* 5. Literal CHAR: 'texto' (no maximo TAM_REGISTRO caracteres) */
    if (caractere == '\'') {
        size_t tamanho = 0;
        avancar(t);                          /* abre aspas */
        while (olhar(t) != '\'' && olhar(t) != '\0') {
            adicionar_caractere(&token, &n, avancar(t));
            tamanho++;
        }
        if (olhar(t) != '\'') {              /* chegou ao fim sem fechar */
            token.tipo = TOKEN_ERRO;
            return token;
        }
        avancar(t);                          /* fecha aspas */
        token.tipo = (tamanho > TAM_REGISTRO) ? TOKEN_ERRO : TOKEN_STRING;
        return token;
    }

    /* 6. Literal INT: sequencia de digitos */
    if (isdigit(caractere)) {
        while (isdigit(olhar(t)))
            adicionar_caractere(&token, &n, avancar(t));
        /* numero colado em letra (ex.: 12abc) e invalido */
        if (isalpha(olhar(t)) || olhar(t) == '_') {
            while (isalnum(olhar(t)) || olhar(t) == '_')
                adicionar_caractere(&token, &n, avancar(t));
            token.tipo = TOKEN_ERRO;
        } else {
            token.tipo = TOKEN_NUMERO;
        }
        return token;
    }

    /* 7. Identificador ou palavra reservada */
    if (isalpha(caractere) || caractere == '_') {
        int estourou = 0;
        while (isalnum(olhar(t)) || olhar(t) == '_') {
            if (n >= MAX_LEXEMA - 1) estourou = 1;
            adicionar_caractere(&token, &n, avancar(t));
        }
        token.tipo = estourou ? TOKEN_ERRO : classificar_palavra(token.lexema);
        return token;
    }

    /* 8. Qualquer outro caractere e invalido */
    adicionar_caractere(&token, &n, avancar(t));
    token.tipo = TOKEN_ERRO;
    return token;
}
```

---
### Parser

O parser recebe a sequência de tokens gerada pelo tokenizador e verifica se a estrutura da consulta faz sentido de acordo com as regras da linguagem SQL.

Ele valida a gramática por meio da **Análise Sintática**. Se você escrever um comando errado,como `FROM usuarios SELECT nome`,o parser verifica a ordem dos tokens e invalida a consulta imediatamente por ela violar as regras de sintaxe do SQL.

Caso a sintaxe esteja correta,o parser constrói uma árvore hierárquica chamada **Árvore Sintática Abstrata**,a qual representa a lógica da operação de forma estruturada para o banco de dados.

``` c
typedef enum {
    CMD_CREATE,
    CMD_INSERT,
    CMD_SELECT
} TipoComando;

typedef struct {Update NOTES.md
    char      nome[MAX_LEXEMA];
    TipoToken tipo;                 /* TOKEN_INT ou TOKEN_CHAR              */
} Coluna;

typedef struct {
    TipoToken tipo;                 /* TOKEN_NUMERO ou TOKEN_STRING            */
    int       numero;                  /* valido se tipo == TOKEN_NUMERO        */
    char      str[MAX_LEXEMA];      /* valido se tipo == TOKEN_STRING     */
} Valor;

typedef struct {
    char      coluna[MAX_LEXEMA];
    TipoToken operacao;                   /* TOKEN_IGUAL, TOKEN_MENOR, ...        */
    Valor     valor;
} Condicao;

typedef struct {
    TipoComando tipo;
    char        tabela[MAX_LEXEMA];

    Coluna      colunas[MAX_COLUNAS];       /* CREATE TABLE             */
    int         numero_colunas;

    Valor       valores[MAX_VALORES];       /* INSERT                   */
    int         numero_valores;

    Condicao    condicoes[MAX_CONDICOES];   /* SELECT ... WHERE         */
    int         numero_condicoes;
} Comando;
```

---
### Catálogo

O catálogo,ou o dicionário de dados,é o repositório interno do banco de dados. Ele armazena os metadados do CraftDB,como tabelas,colunas,tipos de dados,tamanho e  posição (offset) de cada coluna dentro dos registros.

``` c
typedef struct {
    char      nome[MAX_LEXEMA];
    TipoToken tipo;                 /* TOKEN_INT ou TOKEN_CHAR              */
    int       tamanho;              /* bytes ocupados no registro           */
    int       deslocamento;         /* posicao da coluna dentro do registro */
} ColunaCat;

typedef struct {
    char      nome[MAX_LEXEMA];
    char      arquivo[TAM_ARQUIVO]; /* arquivo de dados da tabela (nome.dat)*/
    ColunaCat colunas[MAX_COLUNAS];
    int       numero_colunas;
    int       tamanho_util;         /* soma dos tamanhos das colunas        */
    int       tamanho_registro;     /* sempre TAM_REGISTRO                  */
} TabelaCat;

typedef struct {
    TabelaCat tabelas[MAX_TABELAS];
    int       numero_tabelas;
    char      mensagem[MAX_MESSAGEM];   /* ultimo erro semantico            */
} Catalogo;
```

| Comando | Ação do catálogo |
|---|---|
| `CREATE TABLE` | Registra a tabela, calcula o layout do registro e grava em disco |
| `INSERT` | Confere tabela, quantidade de valores e tipo de cada valor |
| `SELECT` | Confere tabela, colunas do `WHERE` e tipo dos literais |

O catálogo é uma camada separada do parser. A validação semântica é responsabilidade do catálogo,enquanto que a análise sintática é responsabilidade do parser. Dessa forma,o catálogo recebe ASTs corretas.

---
# Módulo 5

## Introdução

O Executor é uma camada responsável pela execução de consultas `SELECT` utilizando a filtragem `WHERE`,reutilizando os módulos já implementados. O seu objetivo é transformar uma representação produzida pelo parser em operações sobre os dados armazenados,aplicar o predicado `WHERE` e retornar só as linhas que atendem a uma determinada condição.

### Visão Geral

#### Row

É a representação lógica de uma linha (tupla) de uma tabela. Ela não conhece páginas,registros ou arquivos: ela só guarda valores como INT e CHAR. 

Ele acessa os valores através da posição e/ou do identificador da coluna. O nome não é diferenciado de maiúscula/minúscula. O tipo definido no catálogo é preservado: ler ou gravar uma coluna INT como CHAR retorna um erro.

Ele é definido em duas `struct`: a primeira representa um campo,a qual contém o nome da coluna,o tipo de token,a quantidade de bytes da coluna,o valor do inteiro (se for INT) e o valor do texto (se for CHAR); a segunda representa a tupla em si,que contém a tabela a qual pertence,os campos da tupla e o número de campos.

```c
typedef struct {
    char      nome[MAX_LEXEMA];     
    TipoToken tipo;                 
    int       tamanho;           
    int32_t   inteiro;            
    char      texto[TAM_CHAR + 1];
} CampoRow;

typedef struct {
    char     tabela[MAX_LEXEMA];    
    CampoRow campos[MAX_COLUNAS];
    int      numero_campos;
} Row;
```  
----

Um row cria uma linha vazia com o esquema da tabela no catálogo: cada campo recebe nome,tipo e tamanho da coluna;valores são iniciados em 0.

``` c
int row_iniciar(Row *row, const TabelaCat *tabela) {
    if (row == NULL || tabela == NULL) {
        fprintf(stderr, "Erro: row_iniciar recebeu argumento NULL\n");
        return -1;
    }

    memset(row, 0, sizeof(*row));
    strcpy(row->tabela, tabela->nome);
    row->numero_campos = tabela->numero_colunas;

    for (int i = 0; i < tabela->numero_colunas; i++) {
        strcpy(row->campos[i].nome, tabela->colunas[i].nome);
        row->campos[i].tipo    = tabela->colunas[i].tipo;
        row->campos[i].tamanho = tabela->colunas[i].tamanho;
    }
    return 0;
}
```

---

Um row resolve o nome da coluna **através da sua posição**,emitindo um erro se a coluna não existe.

``` c
static int row_resolve_nome(const Row *row, const char *nome) {
    int pos = row_posicao_da_coluna(row, nome);
    if (pos < 0) {
        fprintf(stderr, "Erro: coluna '%s' nao existe na tabela '%s'\n",
                nome != NULL ? nome : "(null)", row != NULL ? row->tabela : "?");
    }
    return pos;
}
```

---

Um row define o valor **de acordo com o tipo** e retorna um erro caso o tipo seja diferente

```c
int row_definir_int(Row *row, int pos, int32_t valor) {
    CampoRow *campo = row_campo_mutavel(row, pos);
    if (campo == NULL) {
        return -1;
    }
    if (campo->tipo != TOKEN_INT) {
        fprintf(stderr, "Erro: a coluna '%s' da tabela '%s' e CHAR; nao aceita valor INT\n",
                campo->nome, row->tabela);
        return -1;
    }
    campo->inteiro = valor;
    return 0;
}
```

----

Um row lê o valor da coluna e retorna um erro **caso o tipo seja diferente**

``` c
const char *row_obter_char(const Row *row, int pos) {
    const CampoRow *campo = row_campo(row, pos);
    if (campo == NULL) {
        return NULL;
    }
    if (campo->tipo != TOKEN_CHAR) {
        fprintf(stderr, "Erro: a coluna '%s' da tabela '%s' e INT, nao CHAR\n",
                campo->nome, row->tabela);
        return NULL;
    }
    return campo->texto;
}
```

----

Um row pode ser convertido para um registro de 8 bytes usado pela Árvore B+,seguindo as mesmas restrições do catálogo.

```c
int row_para_registro(const Row *row, Registro *reg) {
    if (row == NULL || reg == NULL) {
        fprintf(stderr, "Erro: row_para_registro recebeu argumento NULL\n");
        return -1;
    }
    if (row->numero_campos < 1 || row->numero_campos > 2 || row->campos[0].tipo != TOKEN_INT) {
        fprintf(stderr, "Erro: a Row da tabela '%s' nao e' compativel com o formato da arvore B+ "
                        "(1a coluna INT e no maximo 2 colunas)\n", row->tabela);
        return -1;
    }

    reg->id    = row->campos[0].inteiro;
    reg->valor = 0;

    if (row->numero_campos == 2) {
        const CampoRow *campo = &row->campos[1];
        if (campo->tipo == TOKEN_INT) {
            reg->valor = campo->inteiro;
        } else if (!empacotar_char(campo->texto, &reg->valor)) {
            fprintf(stderr, "Erro: CHAR da coluna '%s' nao cabe no formato fisico de 4 bytes\n",
                    campo->nome);
            return -1;
        }
    }
    return 0;
}
```
----

Um row também pode ser montado a partir de um registro da Árvore B+.

``` c
int row_de_registro(Row *row, const TabelaCat *tabela, const Registro *reg) {
    if (reg == NULL || row_iniciar(row, tabela) != 0) {
        return -1;
    }
    if (tabela->numero_colunas < 1 || tabela->numero_colunas > 2 ||
        tabela->colunas[0].tipo != TOKEN_INT) {
        fprintf(stderr, "Erro: a tabela '%s' nao e' compativel com o formato da arvore B+\n",
                tabela->nome);
        return -1;
    }

    row->campos[0].inteiro = reg->id;

    if (tabela->numero_colunas == 2) {
        if (tabela->colunas[1].tipo == TOKEN_INT) {
            row->campos[1].inteiro = reg->valor;
        } else {
            desempacotar_char(reg->valor, row->campos[1].texto);
        }
    }
    return 0;
}
```

---
##### Observações

1. O row representa uma nova camada lógica entre o catálogo e o armazenamento:antes o CraftDB trabalhava direto com o registro físico de 8 bytes;com o row é possível visualizar a coluna e a sua linha,em vez de um `int32_t` empacotado.

2. O row é a base para um executor:um operador de varredura devolve rows e um filtro as avalia.Não é mais necessário repassar a tabela.

3. A função mais complexa de row é o `row_inserir`,ela precisa achar a tabela no catálogo,conferir se o esquema do row corresponde ao do catálogo,converter o row para registro (o que pode falhar se o CHAR não caber),trocar o arquivo e reiniciar o cache,inserir na B+ e distinguir duplicata de erro,descarregar o cache e sincronizar o disco (para que a inserção possa sobreviver ao fim do programa).

----
#### Query Validator

É o componente que recebe a AST do Parser,confere a sua integridade estrutural,resolve a tabela no catálogo (e suas colunas),valida operadores e tipos,rejeita funcionalidades não suportadas e retorna uma consulta validada.

Ele não altera o catálogo e não acessa o disco. Os registros e a criação das tabelas são responsabilidades do executor (camada superior). Esse módulo serve só pra validar e rejeitar consultas.

Toda representação validada é representada por três `struct`:

``` c
typedef struct {
    int       id_coluna;       
    TipoToken tipo_coluna;      
    int       tamanho;          
    int       deslocamento; 
    Valor     valor;
} ValorValidado;
```

Representa uma estrutura que valida um INSERT dentro de uma determinada coluna

---

```c
typedef struct {
    int       id_coluna;
    TipoToken tipo_coluna;
    int       tamanho;
    int       deslocamento;
    TipoToken operacao;         
    Valor     valor;
} CondicaoValidada;
```

Representa uma estrutura que valida um WHERE dentro de uma determinada coluna

---

```c
typedef struct {
    int         valida;         
    TipoComando tipo;
    int         id_tabela;     
    
    const TabelaCat *tabela;    
    
    TabelaCat        nova_tabela;                   
                                                                                       
    ValorValidado    valores[MAX_COLUNAS];        
    int              numero_valores;
    CondicaoValidada condicoes[MAX_CONDICOES];    
    int              numero_condicoes;
} ConsultaValidada;
```

Representa uma estrutura que valida a query em si. Ela guarda o código de validação (`int valida`),o comando,o ID da tabela (no catálogo),a própria tabela,os valores validados (INSERT) e as condições validadas (WHERE).

---

A função principal do query validator é `validar_consulta`,a qual valida um comando aceito pelo parser e não modifica o catálogo.

```c
static int validar_consulta(Validador *validador, Catalogo *cat,
                            const Comando *comando, ConsultaValidada *saida)
{
    int ok = 0;

    memset(saida, 0, sizeof *saida);
    validador->mensagem[0] = '\0';

    if (!validar_estrutura(validador, comando))
        return 0;

    saida->tipo = comando->tipo;

    switch (comando->tipo) {
        case CMD_CREATE: ok = validar_create(validador, cat, comando, saida); break;
        case CMD_INSERT: ok = validar_insert(validador, cat, comando, saida); break;
        case CMD_SELECT: ok = validar_select(validador, cat, comando, saida); break;
    }

    if (!ok) {
        memset(saida, 0, sizeof *saida);   /* nada de resultado parcial */
        return 0;
    }
    saida->valida = 1;
    return 1;
}
``` 

---

A função `processar_script` verifica e valida cada comando. Se o comando for um CREATE,ele será registrado só como uma cópia na memória do catálogo,para que os comandos seguintes enxerguem a tabela.

``` c
static int processar_script(Catalogo *cat, const char *texto)
{
    Parser parser;
    Validador validador;
    int numero = 0, rejeitados = 0;

    iniciar_parser(&parser, texto);

    while (parser.atual.tipo != TOKEN_FIM) {
        Comando          comando;
        ConsultaValidada validada;

        numero++;

        if (!parse_comando(&parser, &comando)) {
            printf("[%d] REJEITADO (sintaxe): %s\n", numero, parser.mensagem);
            rejeitados++;
            sincronizar(&parser);
            continue;
        }

        if (!validar_consulta(&validador, cat, &comando, &validada)) {
            printf("[%d] REJEITADO (semantica): %s\n", numero, validador.mensagem);
            rejeitados++;
            continue;
        }

        printf("[%d] OK\n", numero);
        imprimir_consulta_validada(&validada);

        if (validada.tipo == CMD_CREATE)
            cat->tabelas[cat->numero_tabelas++] = validada.nova_tabela;
    }

    printf("\n%d comando(s), %d rejeitado(s).\n", numero, rejeitados);
    return rejeitados;
}
``` 

----

##### Observações

1. O parser só garante que a sintaxe está correta enquanto que o catálogo valida de forma espalhada.Com o validador,o executor (em construção) passa a receber só as consultas já conferidas,como tabela existente,colunas resolvidas,tipos compatíveis e literais que cabem em registros de 8 bytes.Isso pode reduzir o risco de gravar lixo de memória na árvore B+ ou de fazer uma leitura fora dos limites.

2. `ConsultaValidada` traz `id_tabela,id_coluna`,tipo,tamanho e deslocamento.Logo,o executor não precisa buscar tabelas e colunas pelo nome.

3. O pipeline de execução fica `tokenizer --> parser --> query_validator` e cada etapa possuí uma responsabilidade,separando erros de semântica e sintaxe.

4. Se qualquer parte da consulta for inválida,a saída é zerada e nada é executado,o que garante **atomicidade**.

5. Enquanto o executor não consumir `ConsultaValidada`,a mesma verificação é feita duas vezes.

6. A validação só vale para o estado do catálogo no momento em que ocorre:se outro comando alterar o catálogo entre `validar` e `executar`,o resultado pode ficar **defasado**.

7. O catálogo inteiro precisa ser copiado para que possa ser validado.

---
#### Expression Evaluator

É o módulo que **dá significado** às expressões da AST do Parser. A sua função é receber um nó,identificar o seu tipo e devolver um `Value`. A avaliação **não depende** do armazento físico.O módulo só conhece a `Row` e utiliza a sua **API pública**. O Expression Evaluator possuí as seguintes estruturas de dados:

1. `Value`: corresponde a um valor tipado. Nele só o membro correspondente ao tipo é relevante. O buffer de texto é dimensionado para caber tanto em um lexema de literal quanto no texto de uma coluna CHAR. 

``` c
typedef struct {

TipoValor tipo;

int32_t inteiro; /* VALOR_INT */

char texto[MAX_TEXTO_VALOR]; /* VALOR_CHAR */

int booleano; /* VALOR_BOOL: 0 ou 1 */
} Value;
```

2. `Expressao`:  representa um nó da `AST`,o qual é um registro único com os campos de todos os tipos,com o `tipo` indicando quais são válidos. Nele,os filhos de uma comparação são **ponteiros** e não há `malloc`.

``` c
struct Expressao {

TipoExpressao tipo;

Value literal; /* EXPR_LITERAL */

char coluna[MAX_LEXEMA]; /* EXPR_COLUNA */  

TipoToken operador; /* EXPR_COMPARACAO: TOKEN_IGUAL, ... */

const Expressao *esquerda;

const Expressao *direita;
};
``` 

3. `Avaliador`: guarda a última mensagem de erro,semelhante ao `Parser`. Isso dispensa variáveis globais e permite ter várias avaliações independentes.

``` c
typedef struct {

char mensagem[MAX_MESSAGEM]; /* ultima mensagem de erro */

} Avaliador;
```

As principais funções de Expression Evaluator são:

1. `avaliar_expressao`: identifica o tipo de nó e o avalia recursivamente

``` c
static int avaliar_expressao(Avaliador *av, const Expressao *expr, 
                            const Row *row, Value *saida) 
{
    if (av == NULL) 
      return -1;
    if (expr == NULL || saida == NULL)
      return av_erro(av, "avaliar_expressao recebeu argumento NULL");
      switch (expr->tipo) {
       case EXPR_LITERAL:
         *saida = expr->literal;
         return 0;
       case EXPR_COLUNA:
         if (row == NULL)
           return av_erro(av, "coluna '%s' referenciada sem uma Row", expr->coluna);
           return avaliar_coluna(av, expr, row, saida);
           case EXPR_COMPARACAO: {
              Value esq, dir;
              if (expr->esquerda == NULL || expr->direita == NULL)
                 return av_erro(av, "comparacao com operando ausente");
              if (avaliar_expressao(av, expr->esquerda, row, &esq) != 0) return -1;
              if (avaliar_expressao(av, expr->direita, row, &dir) != 0) return -1;
             return comparar_valores(av, expr->operador, &esq, &dir, saida);
            }
}
  return av_erro(av, "tipo de no desconhecido");
}
```

---

2. `avaliar_coluna`: resolve o nome da coluna na `Row`,lê o valor conforme o tipo e devolve um `Value`.

``` c
static int avaliar_coluna(Avaliador *av, const Expressao *expr, const Row *row, Value *saida)
{
    TipoToken tipo;
    int pos = row_posicao_da_coluna(row, expr->coluna);

    if (pos < 0)
        return av_erro(av, "coluna '%s' nao existe na tabela '%s'",
                       expr->coluna, row->tabela);
    if (row_tipo_da_coluna(row, pos, &tipo) != 0)
        return av_erro(av, "nao foi possivel obter o tipo da coluna '%s'", expr->coluna);

    if (tipo == TOKEN_INT) {
        int32_t v;
        if (row_obter_int(row, pos, &v) != 0)
            return av_erro(av, "falha ao ler a coluna INT '%s'", expr->coluna);
        *saida = valor_int(v);
        return 0;
    }

    if (tipo == TOKEN_CHAR) {
        const char *texto = row_obter_char(row, pos);
        if (texto == NULL)
            return av_erro(av, "falha ao ler a coluna CHAR '%s'", expr->coluna);
        *saida = valor_char(texto);
        return 0;
    }

    return av_erro(av, "coluna '%s' possui tipo nao suportado", expr->coluna);
}
```

---

3. `comparar_valores`: verifica a compatibilidade de tipos,compara e aplica o operador.

``` c
static int comparar_valores(Avaliador *av, TipoToken op, const Value *a, const Value *b,
                            Value *saida)
{
    int cmp;

    if (a->tipo != b->tipo)
        return av_erro(av, "tipos incompativeis na comparacao: %s %s %s",
                       nome_tipo_valor(a->tipo), simbolo_comparacao(op),
                       nome_tipo_valor(b->tipo));

    switch (a->tipo) {
        case VALOR_INT:
            cmp = (a->inteiro > b->inteiro) - (a->inteiro < b->inteiro);
            break;
        case VALOR_CHAR:
            cmp = strcmp(a->texto, b->texto);
            break;
        default:
            return av_erro(av, "comparacao nao suportada para o tipo %s",
                           nome_tipo_valor(a->tipo));
    }

    switch (op) {
        case TOKEN_IGUAL:       *saida = valor_bool(cmp == 0); return 0;
        case TOKEN_DIFERENTE:   *saida = valor_bool(cmp != 0); return 0;
        case TOKEN_MENOR:       *saida = valor_bool(cmp <  0); return 0;
        case TOKEN_MENOR_IGUAL: *saida = valor_bool(cmp <= 0); return 0;
        case TOKEN_MAIOR:       *saida = valor_bool(cmp >  0); return 0;
        case TOKEN_MAIOR_IGUAL: *saida = valor_bool(cmp >= 0); return 0;
        default:
            return av_erro(av, "operador de comparacao invalido");
    }
}
```

----

4. `avaliar_where`: avalia todas as condições do `WHERE` ligadas por `AND`.

``` c
static int avaliar_where(Avaliador *av, const Comando *comando, const Row *row, int *resultado)
{
    if (av == NULL)
        return -1;
    if (comando == NULL || resultado == NULL)
        return av_erro(av, "avaliar_where recebeu argumento NULL");

    *resultado = 1;
    for (int i = 0; i < comando->numero_condicoes; i++) {
        ExprCondicao arvore;
        Value        v;

        expr_de_condicao(&arvore, &comando->condicoes[i]);
        if (avaliar_expressao(av, &arvore.comparacao, row, &v) != 0)
            return -1;
        if (!v.booleano) {
            *resultado = 0;
            return 0;
        }
    }
    return 0;
}
```

---

5. `expr_de_valor,expr_condicao`: convertem `Valor` e `Condicao` em nós de expressão.

``` c

static Expressao expr_de_valor(const Valor *v)
{
    if (v->tipo == TOKEN_NUMERO)
        return expr_literal(valor_int((int32_t)v->numero));
    return expr_literal(valor_char(v->str));
}

static void expr_de_condicao(ExprCondicao *dest, const Condicao *c)
{
    dest->coluna     = expr_coluna(c->coluna);
    dest->literal    = expr_de_valor(&c->valor);
    dest->comparacao = expr_comparacao(c->operacao, &dest->coluna, &dest->literal);
}
```

---

##### Observações

1. O Expression Evaluator utiliza a API da Row a fim de manter o isolamento do armazenamento físico. 

2. Ele não utiliza nós com ponteiros para evitar vazamentos de memória. 

3. A função mais complexa de se implementar foi `avaliar_expressao` devido a sua **recursividade**.

4. A resolução de colunas por nome a cada linha **não escala bem**. Resolver a posição uma única vez antes de cada percurso elimina o custo da busca linear.

5. Não há `OR,NULL` ou `NOT`,pois o parser não cria esses nós.

6. Os erros de tipo e coluna só aparecem durante a avaliação da primeira linha,em vez de antes do percurso.

---
#### Predicate Evaluator

O Predicate Evaluator avalia expressões cujo resultado é **verdadeiro** ou **falso**,como:

``` sql
id >= 10 AND nome = 'caio';
id < 10 OR NOT(nome = 'ana');
``` 

Ele não sabe nada sobre páginas,cache ou B+,ele só trabalha com a representação lógica das linhas (Row),**reaproveitando** o Expression Evaluator para resolver colunas,literais e comparações.

O Predicate Evaluator separa um `SELECT` de um `SELECT ... WHERE...`. Sem ele,não há filtragem de expressões.

O Predicate Evaluator possuí as seguintes estruturas:

1. `Predicado`: é um **nó** de uma árvore. Nele,as folhas são constantes ou comparações e os nós internos são operadores lógicos. Os filhos são ponteiros e o chamador é o dono dos nós,cabendo a ele mantê-los vivos até o final da avaliação. Portanto,não há `malloc`.

``` c
struct Predicado {
    TipoPredicado tipo;

    int           constante;        /* PRED_CONSTANTE: 0 ou 1                         */
    Expressao     comparacao;       /* PRED_COMPARACAO: raiz EXPR_COMPARACAO          */

    const Predicado *esquerda;      /* PRED_AND / PRED_OR / PRED_NOT (operando unico) */
    const Predicado *direita;       /* PRED_AND / PRED_OR                             */
};
```

---

2. `PredCondicao`: agrupa a árvore de expressão de uma condição do `Parser` (`ExprCondicao`) junto com o `Predicado` que a envolve. A sua função é manter os nós vivos na stack do caller.

``` c
typedef struct {
    ExprCondicao arvore;
    Predicado    predicado;
} PredCondicao;
```

---

As principais funções do Predicate Evaluator são:

1. `avaliar_predicado`: avalia a árvore de predicados contra a Row e devolve `1` ou `0` em `*resultado` 

``` c
static int avaliar_predicado(Avaliador *av, const Predicado *predicado, const Row *row,
                             int *resultado)
{
    if (av == NULL)
        return -1;
    if (resultado == NULL)
        return av_erro(av, "avaliar_predicado recebeu resultado NULL");
    return pred_avaliar(av, predicado, row, 0, resultado);
}
```
---

2. `linha_permanece`: também avalia a árvore de predicados,mas o predicado `NULL` significa "sem filtro",indicando que a linha permanece.

``` c
static int linha_permanece(Avaliador *av, const Predicado *predicado, const Row *row,
                           int *permanece)
{
    if (av == NULL)
        return -1;
    if (permanece == NULL)
        return av_erro(av, "linha_permanece recebeu argumento NULL");
    if (predicado == NULL) {
        *permanece = 1;
        return 0;
    }
    return avaliar_predicado(av, predicado, row, permanece);
}
```

----

3. `linha_permanece_where`: aplica o `WHERE` de um comando do parser. Em casos de erro,a linha não deve ser incluída no resultado.

``` c
static int linha_permanece_where(Avaliador *av, const Comando *comando, const Row *row,
                                 int *permanece)
{
    if (av == NULL)
        return -1;
    if (comando == NULL || permanece == NULL)
        return av_erro(av, "linha_permanece_where recebeu argumento NULL");

    *permanece = 1;
    for (int i = 0; i < comando->numero_condicoes; i++) {
        PredCondicao pc;
        int          ok;

        pred_de_condicao(&pc, &comando->condicoes[i]);
        if (avaliar_predicado(av, &pc.predicado, row, &ok) != 0)
            return -1;
        if (!ok) {
            *permanece = 0;
            return 0;
        }
    }
    return 0;
}
```

----

A função mais complexa é `pred_avaliar`,por envolver recursão,operandos NULL e limites de profundidade. Combinar `pred_avaliar` com `and` e `or` envolve resolver várias garantias ao mesmo tempo.

---
##### Observações

1. Não há `NULL`,logo `AND,OR e NOT` só assumem verdadeiro ou falso.

2. Os erros de tipos **dependem dos dados**,logo um `id >= 30 AND nome = 10` só falha nas linhas em que `id >= 30`.

3. Árvores profundas são rejeitadas devido ao limite de profundidade ser fixado em 64.

---
#### Query Result

É uma interface para consumir o resultado de um `SELECT`,como os metadados das colunas projetadas,as linhas materializadas e o acesso tipado aos valores. Antes dele,o CraftDB sabia produzir dados por meio do pipeline Page -> Cache -> B+ -> Row,mas os consumidores precisavam decidir como receber o resultado das consultas. No `catalog.c`,a função `catalog_executar_select` imprime dentro de um callback; em `row.c`, a função `row_pecorrer` entrega uma linha por vez. O Query Result fecha essa lacuna,sendo um objeto que carrega **o que foi projetado,o que foi encontrado e a forma de leitura**. Quem consome o resultado,depende só de Query Result.

As principais estruturas de dados de Query Result são:

1. `ColunaResultado`: representa os metadados de uma coluna projetada.

``` c
typedef struct {
    char      nome[MAX_LEXEMA];  /* nome da coluna (grafia do catalogo)        */
    TipoToken tipo;              /* TOKEN_INT ou TOKEN_CHAR                    */
    int       tamanho;           /* bytes da coluna (limite do CHAR)           */
    int       posicao_origem;    /* posicao da coluna na tabela (base 0)       */
} ColunaResultado;
```

---

2. `ValorResultado`: representa o valor de uma célula.

```c
typedef struct {
    int32_t inteiro;             /* se a coluna for TOKEN_INT                  */
    char    texto[TAM_CHAR + 1]; /* se a coluna for TOKEN_CHAR                 */
} ValorResultado;
```

---

3. `LinhaResultado`: representa uma linha do resultado,sendo um valor por coluna projetada,na ordem dos metadados.

```c
typedef struct {
    ValorResultado valores[MAX_COLUNAS];
} LinhaResultado;
```

---

As principais funções de Query Result são:

1. `qr_iniciar`: cria um resultado vazio,projetando colunas e nomes da tabela. A ordem começa a partir de `NULL`  ou `0`.

```c
int qr_iniciar(QueryResult *qr, const TabelaCat *tabela,
               const char *const *nomes, int n) {
    if (qr == NULL || tabela == NULL) {
        fprintf(stderr, "Erro: qr_iniciar recebeu argumento NULL\n");
        return -1;
    }

    memset(qr, 0, sizeof(*qr));
    strcpy(qr->tabela, tabela->nome);

    int todas = (nomes == NULL || n == 0);
    int total = todas ? tabela->numero_colunas : n;

    if (total < 0 || total > MAX_COLUNAS) {
        fprintf(stderr, "Erro: projecao com %d coluna(s); o maximo e %d\n", total, MAX_COLUNAS);
        return -1;
    }

    for (int i = 0; i < total; i++) {
        int origem = i;
        if (!todas) {
            if (nomes[i] == NULL) {
                fprintf(stderr, "Erro: nome de coluna NULL na projecao (posicao %d)\n", i);
                memset(qr, 0, sizeof(*qr));
                return -1;
            }
            origem = tabela_buscar_coluna(tabela, nomes[i]);
            if (origem < 0) {
                fprintf(stderr, "Erro: coluna '%s' nao existe na tabela '%s'\n",
                        nomes[i], tabela->nome);
                memset(qr, 0, sizeof(*qr));
                return -1;
            }
        }

        const ColunaCat *c = &tabela->colunas[origem];
        strcpy(qr->colunas[i].nome, c->nome);
        qr->colunas[i].tipo           = c->tipo;
        qr->colunas[i].tamanho        = c->tamanho;
        qr->colunas[i].posicao_origem = origem;
    }
    qr->numero_colunas = total;
    return 0;
}
```

2. `qr_adicionar_row`: projeta uma row sobre as colunas do resultado e acrescenta no final

```c
int qr_adicionar_row(QueryResult *qr, const Row *row) {
    if (qr == NULL || row == NULL) {
        fprintf(stderr, "Erro: qr_adicionar_row recebeu argumento NULL\n");
        return -1;
    }
    if (!contexto_igual(qr->tabela, row->tabela)) {
        fprintf(stderr, "Erro: a Row da tabela '%s' nao pertence ao resultado da tabela '%s'\n",
                row->tabela, qr->tabela);
        return -1;
    }

    /* valida tudo antes de alocar/gravar, para nao deixar linha pela metade */
    for (int i = 0; i < qr->numero_colunas; i++) {
        int origem = qr->colunas[i].posicao_origem;
        if (origem >= row->numero_campos || row->campos[origem].tipo != qr->colunas[i].tipo) {
            fprintf(stderr, "Erro: a Row nao confere com a coluna '%s' do resultado\n",
                    qr->colunas[i].nome);
            return -1;
        }
    }
    if (qr_garantir_capacidade(qr) != 0) {
        return -1;
    }

    LinhaResultado *linha = &qr->linhas[qr->numero_linhas];
    memset(linha, 0, sizeof(*linha));
    for (int i = 0; i < qr->numero_colunas; i++) {
        const CampoRow *campo = &row->campos[qr->colunas[i].posicao_origem];
        if (campo->tipo == TOKEN_INT) {
            linha->valores[i].inteiro = campo->inteiro;
        } else {
            strcpy(linha->valores[i].texto, campo->texto);
        }
    }
    qr->numero_linhas++;
    return 0;
}
```

3. `qr_executar`: varre a tabela em ordem crescente da chave,aplica o filtro opcional e monta o resultado,devolvendo o número de linhas. Essa função é a mais custosa,já que ela acessa os módulos abaixo dela,como `page,cache e b_plus_tree`. A função `pecorrer_registros` segue a lista encadeada de folhas e cada leitura de folhas passa por `fixar()`. Sendo assim,cada folha é um **miss**.

```c
int qr_executar(Catalogo *cat, const char *nome_tabela,
                const char *const *nomes, int n,
                int (*filtro)(const Row *, void *), void *arg,
                QueryResult *qr) {
    if (cat == NULL || nome_tabela == NULL || qr == NULL) {
        fprintf(stderr, "Erro: qr_executar recebeu argumento NULL\n");
        return -1;
    }

    const TabelaCat *tabela = catalogo_buscar_tabela(cat, nome_tabela);
    if (tabela == NULL) {
        fprintf(stderr, "Erro: tabela '%s' nao existe no catalogo\n", nome_tabela);
        return -1;
    }
    if (qr_iniciar(qr, tabela, nomes, n) != 0) {
        return -1;
    }

    ContextoQR ctx = { qr, filtro, arg, 0 };
    if (row_percorrer(cat, nome_tabela, adaptador_qr, &ctx) < 0 || ctx.erro) {
        qr_liberar(qr);
        return -1;
    }
    return qr->numero_linhas;
}
```

----
##### Observações

1. `qr_executar` só devolve o controle depois de ler a tabela inteira ou todas as linhas aprovadas pelo filtro. Em tabelas grandes isso aumenta a latência até a primeira linha.

2. O filtro recebe a `Row` completa e não a projeção.

3. As linhas reservam `MAX_COLUNAS` mesmo com projeção menor.

4. `selecionar_arquivo_tabela` reinicia o cache a cada consulta e `fixar` reabre o arquivo para contar as páginas.

---

#### Table Scan

É um operador de **varredura sequencial**. Ele pecorre todos os registros armazenados e entrega tuplas lógicas (row) uma por uma,seguindo o modelo iterador.O table scan do CraftDB não implementa WHERE:toda tupla que for válida será entregue.

O table scan utiliza os módulos anteriores da seguinte forma:

1. Catálogo:é usado para **localizar a tabela pelo nome**.

2. Árvore B+:é usada para **armazenar metadados**.A página 0 guarda a raiz,os dados ficam nas folhas.O scan desce da raiz até as folhas da esquerda e segue a cadeia de folhas.

3. Cache:é usado para **fixar** e **soltar** páginas.Como a varredura é somente de leitura,as páginas **não são** marcadas como sujas.A varredura mantém só um pin na folha corrente,sendo liberado ao chegar no fim,em caso de erro,ou quando a operação de scan é finalizada.O cache não pode ser reiniciado enquanto a varredura estiver sendo feita no meio de uma folha,pois ele recusa páginas fixadas.

4. Page:é usado para **alocação** e **desserialização** de registros.

5. Row:é usado para **montar** a tupla lógica a partir de um registro físico.

----

A `struct` do Table Scan é composta por:metadados de uma tabela pertecente ao catálogo;um valor para informar se a operação está em andamento(`aberta`) e outro para informar se ela foi finalizada(`terminada`);também há um valor para informar a próxima folha a ser aberta,outro para informar o número de folhas abertas e um que informa a folha fixada;também há um inteiro que informa se há um pin ativo;o buffer de dados da página,o próximo slot e o número de chaves da folha(`slots_ocupados) compõem os últimos campos.

``` c
typedef struct {
    const TabelaCat *tabela;       
    int              aberta;       
    int              terminada;   

    int              proxima_folha; 
    int              folhas_abertas;
    int              pagina_atual;  
    int              fixada;       
    unsigned char   *dados;         
    int              proximo_slot; 
    int              slots_ocupados;
} TableScan;
```

---

O table scan consulta o catálogo,aponta o sistema de páginas para o arquivo da tabela,lê a raiz nos metadados e localiza a primeira folha.

``` c
int table_scan_abrir(TableScan *scan, Catalogo *cat, const char *nome_tabela) {
    if (scan == NULL || cat == NULL || nome_tabela == NULL) {
        fprintf(stderr, "Erro: table_scan_abrir recebeu argumento NULL\n");
        return -1;
    }
    memset(scan, 0, sizeof(*scan));
    scan->proxima_folha = SEM_PAGINA;

    const TabelaCat *tabela = catalogo_buscar_tabela(cat, nome_tabela);
    if (tabela == NULL) {
        fprintf(stderr, "Erro: tabela '%s' nao existe no catalogo\n", nome_tabela);
        return -1;
    }
    if (!selecionar_arquivo_tabela(cat, tabela)) {
        fprintf(stderr, "Erro: %s\n", cat->mensagem);
        return -1;
    }

    int primeira;
    if (table_scan_localizar_primeira_folha(tabela, &primeira) != 0) {
        return -1;
    }

    scan->tabela        = tabela;
    scan->proxima_folha = primeira;
    scan->aberta        = 1;
    return 0;
}
```

Enquanto o table scan continuar operando,o catálogo não pode ser movido.Além disso,nenhuma página é fixada até a primeira chamada `next()`.

---

```c
int table_scan_next(TableScan *scan, Row *saida) {
    if (scan == NULL || saida == NULL) {
        fprintf(stderr, "Erro: table_scan_next recebeu argumento NULL\n");
        return -1;
    }
    if (!scan->aberta) {
        fprintf(stderr, "Erro: table_scan_next chamado em varredura nao aberta\n");
        return -1;
    }

    while (!scan->terminada) {
        /* 1) Sem folha corrente: abre a proxima da cadeia */
        if (!scan->fixada) {
            int r = table_scan_abrir_proxima_pagina(scan);
            if (r < 0) {
                return table_scan_falhar(scan);
            }
            if (r == 0) {
                scan->terminada = 1; /* cadeia acabou: fim real */
                break;
            }
        }

        /* 2) Percorre os slots da folha corrente */
        while (scan->proximo_slot < MAX_CHAVES) {
            int slot = scan->proximo_slot++;

            if (!slot_esta_ocupado(slot, scan->slots_ocupados)) {
                continue; /* slot livre: ignorado */
            }

            /* 3) Reconstroi a tupla: bytes -> Registro -> Row */
            Registro reg;
            desserializar_registro(scan->dados + OFFSET_REGISTROS + (size_t)slot * TAMANHO_REGISTRO,
                                   &reg);
            if (row_de_registro(saida, scan->tabela, &reg) != 0) {
                return table_scan_falhar(scan);
            }
            return 1;
        }

        /* 4) Slots esgotados: libera o pin e passa para a proxima folha */
        if (table_scan_liberar_pagina(scan) != 0) {
            return table_scan_falhar(scan);
        }
    }

    return 0; /* fim da varredura */
}
``` 
----

Após a varredura,todos os pins (que estiverem ativos) são liberados por segurança.

```c
nt table_scan_fechar(TableScan *scan) {
    if (scan == NULL) {
        return -1;
    }
    int status = table_scan_liberar_pagina(scan);
    scan->aberta = 0;
    scan->terminada = 1;
    return status;
}
```


---
#### Query Executor

Executa um `SELECT` já analisado pelo Parser e retorna um `QueryResult`. Ele é o submódulo que liga todos os anteriores em um fluxo único e ordenado. As principais funções dele são:

1. `executar_consulta`: executa o `SELECT` sobre o catálogo e retorna o número de linhas.

``` c
static int executar_consulta(Executor *ex, Catalogo *cat, const Comando *comando,
                             const char *const *projecao, int n_projecao,
                             QueryResult *resultado)
{
    ConsultaValidada validada;

    if (ex == NULL)
        return -1;
    iniciar_executor(ex);

    if (cat == NULL || comando == NULL || resultado == NULL)
        return ex_erro(ex, "executar_consulta recebeu argumento NULL");

    memset(resultado, 0, sizeof *resultado);    /* estado limpo em qualquer falha */

    if (comando->tipo != CMD_SELECT)
        return ex_erro(ex, "o executor so processa SELECT");

    /* 1) validar */
    if (executor_validar(ex, cat, comando, projecao, n_projecao, &validada) != 0)
        return -1;

    /* 2) resultado com os metadados da projecao */
    if (qr_iniciar(resultado, validada.tabela, projecao, n_projecao) != 0)
        return ex_erro(ex, "nao foi possivel iniciar o resultado da tabela '%s'",
                       validada.tabela->nome);

    /* 3..8) varredura, WHERE, projecao e montagem do resultado */
    if (executor_varrer(ex, cat, comando, validada.tabela, resultado) != 0) {
        qr_liberar(resultado);
        return -1;
    }
    return resultado->numero_linhas;
}
```

---

2. `executor_validar_projecao`: confere a projeção contra a tabela já resolvida

``` c
static int executor_validar_projecao(Executor *ex, const TabelaCat *tabela,
                                     const char *const *nomes, int n)
{
    if (nomes == NULL || n == 0)
        return 0;

    if (n < 0 || n > MAX_COLUNAS)
        return ex_erro(ex, "projecao com %d coluna(s); o maximo e %d", n, MAX_COLUNAS);

    for (int i = 0; i < n; i++) {
        if (nomes[i] == NULL)
            return ex_erro(ex, "projecao: nome de coluna NULL (posicao %d)", i);
        if (tabela_buscar_coluna(tabela, nomes[i]) < 0)
            return ex_erro(ex, "projecao: coluna '%s' nao existe na tabela '%s'",
                           nomes[i], tabela->nome);
    }
    return 0;
}
``` 

---

3. `executor_processar_linha`: processa uma row,projeta as colunas e acrescenta a linha ao resultado.

``` c
static int executor_processar_linha(Executor *ex, const Comando *comando, const Row *row,
                                    Avaliador *av, QueryResult *resultado)
{
    int permanece = 0;

    ex->linhas_varridas++;

    /* WHERE: erro de avaliacao nunca vira "falso" em silencio */
    if (linha_permanece_where(av, comando, row, &permanece) != 0)
        return ex_erro(ex, "WHERE: %s", av->mensagem);

    if (!permanece) {                       /* resultado != TRUE: descarta */
        ex->linhas_descartadas++;
        return 0;
    }

    /* qr_adicionar_row() aplica a projecao (colunas e ordem dos metadados) e
       grava a linha projetada. Mensagem detalhada vai para stderr. */
    if (qr_adicionar_row(resultado, row) != 0)
        return ex_erro(ex, "falha ao adicionar a linha projetada ao resultado de '%s'",
                       resultado->tabela);
    return 0;
}
```

---

4. `executor_varrer`:  abre o table scan,entrega cada tupla ao `executor_processar_linha` e fecha a varredura.

``` c
static int executor_varrer(Executor *ex, Catalogo *cat, const Comando *comando,
                           const TabelaCat *tabela, QueryResult *resultado)
{
    TableScan scan;
    Avaliador av;
    Row       row;
    int       r;
    int       status = 0;

    iniciar_avaliador(&av);

    if (table_scan_abrir(&scan, cat, tabela->nome) != 0)
        return ex_erro(ex, "nao foi possivel abrir a varredura da tabela '%s'", tabela->nome);

    while ((r = table_scan_next(&scan, &row)) == 1) {
        status = executor_processar_linha(ex, comando, &row, &av, resultado);
        if (status != 0)
            break;
    }

    if (status == 0 && r < 0)
        status = ex_erro(ex, "falha durante a varredura da tabela '%s'", tabela->nome);

    if (table_scan_fechar(&scan) != 0 && status == 0)
        status = ex_erro(ex, "falha ao fechar a varredura da tabela '%s'", tabela->nome);

    return status;
}
```
---

##### Observações

1. O Query Executor valida antes de abrir a varredura,pois uma consulta inválida não toca o disco e nem o cache.

2. Um erro de avaliação do `WHERE` aborta a consulta,pois ele pode descartar linhas por engano.

---
#### Index Scan

O Index Scan utiliza a Árvore B+ em vez do Table Scan. Ele descobre quais predicados do `WHERE` podem virar limites de busca,desce até a folha do limite inferior e anda pela cadeia de folhas até passar do limite superior. Só as linhas que passam por uma reavaliação do `WHERE` completa são entregues.

As principais funções do Index Scan são:

1. `catalogo_listar_indices`: consulta o catálogo e preenche a lista com todos os índices da tabela. Ele só ler os metadados.

``` c
static int catalogo_listar_indices(const Catalogo *cat, const TabelaCat *tabela,
                                   ListaIndices *lista) {
    memset(lista, 0, sizeof(*lista));
    if (cat == NULL || tabela == NULL) return 0;

    /* a) A arvore B+ da tabela e' chaveada pela 1a coluna, que deve ser INT. */
    if (tabela->numero_colunas >= 1 && tabela->colunas[0].tipo == TOKEN_INT) {
        IndiceDisponivel *ix = &lista->itens[lista->quantidade++];
        snprintf(ix->nome, sizeof(ix->nome), "pk_%s", tabela->nome);
        snprintf(ix->arquivo, sizeof(ix->arquivo), "%s", tabela->arquivo);
        ix->coluna       = 0;
        ix->tipo         = TOKEN_INT;
        ix->unico        = 1;
        ix->ordenado     = 1;
        ix->clusterizado = 1;
        ix->executavel   = 1;
    }

    /* b) Indices registrados por CREATE INDEX nesta tabela. */
    for (int i = 0; i < cat->numero_indices; i++) {
        const IndiceCat *reg = &cat->indices[i];
        if (!contexto_igual(reg->tabela, tabela->nome)) continue;

        /* Metadado incoerente com a tabela: ignora em vez de indexar fora do vetor. */
        if (reg->indice_coluna < 0 || reg->indice_coluna >= tabela->numero_colunas) {
            fprintf(stderr, "Aviso: indice '%s' aponta para coluna inexistente (%d); ignorado\n",
                    reg->nome, reg->indice_coluna);
            continue;
        }
        if (lista->quantidade >= MAX_INDICES_TABELA) {
            fprintf(stderr, "Aviso: tabela '%s' tem mais indices que o suportado (%d); excedentes ignorados\n",
                    tabela->nome, MAX_INDICES_TABELA);
            break;
        }

        IndiceDisponivel *ix = &lista->itens[lista->quantidade++];
        snprintf(ix->nome, sizeof(ix->nome), "%s", reg->nome);
        snprintf(ix->arquivo, sizeof(ix->arquivo), "%s", reg->arquivo);
        ix->coluna       = reg->indice_coluna;
        ix->tipo         = reg->tipo_chave;
        ix->unico        = 0;      /* o catalogo nao registra unicidade */
        ix->ordenado     = 1;      /* e' uma arvore B+ */
        ix->clusterizado = 0;      /* a folha nao guarda o registro da tabela */
        ix->executavel   = 0;      /* arvore .idx nao e' populada pelo INSERT (ver cabecalho) */
    }
    return lista->quantidade;
}
```
---

2. `bplus_verificar_operacoes`: acessa a Árvore B+ e valida as suas capacidades.

``` c
static int bplus_verificar_operacoes(BPlusCapacidades *cap) {
    memset(cap, 0, sizeof(*cap));

    int raiz = ler_raiz();
    int total = total_paginas_alocadas();
    if (raiz <= PAGINA_METADADOS || raiz >= total) {
        fprintf(stderr, "Erro: raiz da arvore B+ invalida (%d)\n", raiz);
        return -1;
    }
    No no;
    if (ler_no(raiz, &no) != 0) return -1;
    if (no.tipo != NO_FOLHA && no.tipo != NO_INTERNO) {
        fprintf(stderr, "Erro: no raiz da arvore B+ com tipo desconhecido (%d)\n", (int)no.tipo);
        return -1;
    }

    cap->busca_pontual     = 1;
    cap->percurso_ordenado = 1;
    cap->parada_antecipada = 1;
    cap->posicionamento    = 1;
    cap->folhas_encadeadas = 1;
    return 0;
}
```

---

3. `planejar_index_scan`: avalia cada índice executável da lista e escolhe aquele que absorve mais condições do WHERE. 

```c
static void planejar_index_scan(const TabelaCat *tabela, const Comando *cmd,
                                const ListaIndices *indices, const BPlusCapacidades *cap,
                                PlanoIndexScan *melhor) {
    memset(melhor, 0, sizeof(*melhor));
    for (int i = 0; i < indices->quantidade; i++) {
        if (!indices->itens[i].executavel) continue;
        PlanoIndexScan candidato;
        planejar_com_indice(tabela, cmd, &indices->itens[i], cap, &candidato);
        if (candidato.usa_indice &&
            (!melhor->usa_indice || candidato.condicoes_no_indice > melhor->condicoes_no_indice)) {
            *melhor = candidato;
        }
    }
}
```
---

4. `index_scan_abrir`: valida o `SELECT` contra o catálogo,descobre os índices,confere as operações da B+,planeja e posicione o índice no limite inferior.

``` c
int index_scan_abrir(IndexScan *scan, Catalogo *cat, const Comando *cmd) {
    if (scan == NULL || cat == NULL || cmd == NULL) {
        fprintf(stderr, "Erro: index_scan_abrir recebeu argumento NULL\n");
        return -1;
    }
    memset(scan, 0, sizeof(*scan));
    scan->terminada = 1;

    if (cmd->tipo != CMD_SELECT) {
        fprintf(stderr, "Erro: index_scan_abrir exige um comando SELECT\n");
        return -1;
    }

    /* Catalogo: tabela existe, colunas do WHERE existem, tipos dos literais conferem */
    const TabelaCat *tabela = catalogo_buscar_tabela(cat, cmd->tabela);
    if (tabela == NULL) {
        fprintf(stderr, "Erro: tabela '%s' nao existe no catalogo\n", cmd->tabela);
        return -1;
    }
    if (!catalogo_validar_select(cat, cmd)) {
        fprintf(stderr, "Erro: %s\n", cat->mensagem);
        return -1;
    }

    /* 1) indices disponiveis (so metadados: pode ser feito antes de trocar de arquivo) */
    ListaIndices indices;
    catalogo_listar_indices(cat, tabela, &indices);

    /* O Pager precisa apontar para o arquivo da tabela antes de qualquer leitura */
    if (!selecionar_arquivo_tabela(cat, tabela)) {
        fprintf(stderr, "Erro: %s\n", cat->mensagem);
        return -1;
    }

    /* 2) operacoes da B+  e  3) predicados indexaveis */
    BPlusCapacidades cap;
    if (bplus_verificar_operacoes(&cap) != 0) return -1;

    scan->tabela  = tabela;
    scan->comando = cmd;
    planejar_index_scan(tabela, cmd, &indices, &cap, &scan->plano);

    if (!scan->plano.usa_indice) return INDEX_SCAN_NAO_APLICAVEL;

    iniciar_avaliador(&scan->avaliador);
    scan->aberta = 1;

    if (scan->plano.vazio) return 0;     /* contradicao: terminada=1, sem I/O no indice */

    /* 4) posiciona na folha do limite inferior */
    if (index_scan_posicionar(scan, (int32_t)scan->plano.inferior) != 0) {
        scan->aberta = 0;
        return -1;
    }
    scan->terminada = 0;
    return 0;
}
```

---

##### Observações

1. Não há suporte a chaves `CHAR` e `OR.`

2. Só há uma faixa por varredura

3. Não há decisão automática entre Index Scan e Table Scan.

---
#### Filter

É o operador de filtragem do modelo iterador. Ele recebe as tuplas de um operador filho,avalia um predicado sobre cada um e entrega só as tuplas que o satisfazem. 

A interface `Operador`  é um contexto opaco com três ponteiros de função: qualquer coisa que a preencha pode ser um filho de um `Filter`.

A estrutura `Filter` armazena os três primeiros campos como entradas guardados por `filter_iniciar`. Os demais campos são estados de execução,preparados por `filter_abrir`.

As principais funções são:

1. `filter_iniciar`: zera a estrutura e guarda as três referências,sem abrir o filho. Ela rejeita filtro e filho `NULL`.

``` c
int filter_iniciar(Filter *filtro, Operador *filho, const Predicado *predicado,
                   Avaliador *avaliador)
{
    if (filtro == NULL) {
        fprintf(stderr, "Erro: filter_iniciar recebeu filtro NULL\n");
        return -1;
    }
    memset(filtro, 0, sizeof *filtro);

    if (!operador_completo(filho)) {
        fprintf(stderr, "Erro: filter_iniciar recebeu operador filho NULL ou incompleto\n");
        return -1;
    }
    if (avaliador == NULL) {
        fprintf(stderr, "Erro: filter_iniciar recebeu avaliador NULL\n");
        return -1;
    }

    filtro->filho     = filho;
    filtro->predicado = predicado;
    filtro->avaliador = avaliador;
    return 0;
}
``` 

----

2. `filter_abrir`: confere se o filtro foi iniciado e que não está aberto,reinicia o avaliador,zera os contadores e a flag `terminado`,abre o filho e só então marca `aberto = 1`.

``` c
int filter_abrir(Filter *filtro)
{
    if (filtro == NULL || !operador_completo(filtro->filho) || filtro->avaliador == NULL) {
        fprintf(stderr, "Erro: filter_abrir chamado em filtro nao iniciado\n");
        return -1;
    }
    if (filtro->aberto) {
        fprintf(stderr, "Erro: filter_abrir chamado em filtro ja aberto\n");
        return -1;
    }

    iniciar_avaliador(filtro->avaliador);
    filtro->terminado          = 0;
    filtro->linhas_lidas       = 0;
    filtro->linhas_descartadas = 0;

    if (filtro->filho->abrir(filtro->filho->contexto) != 0) {
        fprintf(stderr, "Erro: filter nao conseguiu abrir o operador filho\n");
        return -1;
    }
    filtro->aberto = 1;
    return 0;
}
``` 

---

3. `filter_next`: puxa as tuplas do filho,descartando as que não satisfazem o predicado e entrega a primeira tupla que o satisfaça.

``` c
int filter_next(Filter *filtro, Row *saida)
{
    if (filtro == NULL || saida == NULL) {
        fprintf(stderr, "Erro: filter_next recebeu argumento NULL\n");
        return -1;
    }
    if (!filtro->aberto) {
        fprintf(stderr, "Erro: filter_next chamado em filtro nao aberto\n");
        return -1;
    }

    while (!filtro->terminado) {
        int r = filtro->filho->next(filtro->filho->contexto, saida);

        if (r < 0) {
            filtro->terminado = 1;
            return -1;
        }
        if (r == 0) {                       /* filho esgotado: fim real */
            filtro->terminado = 1;
            break;
        }
        filtro->linhas_lidas++;

        int permanece = 0;
        if (linha_permanece(filtro->avaliador, filtro->predicado, saida, &permanece) != 0) {
            fprintf(stderr, "Erro: filter: falha ao avaliar o predicado: %s\n",
                    filtro->avaliador->mensagem);
            filtro->terminado = 1;
            return -1;
        }
        if (permanece)
            return 1;

        filtro->linhas_descartadas++;
    }
    return 0;
}
``` 
---

4. `filter_fechar`: fecha o filho e encerra o filter.

``` c
int filter_fechar(Filter *filtro)
{
    int status = 0;

    if (filtro == NULL)
        return -1;

    if (filtro->aberto) {
        if (filtro->filho->fechar(filtro->filho->contexto) != 0) {
            fprintf(stderr, "Erro: filter nao conseguiu fechar o operador filho\n");
            status = -1;
        }
        filtro->aberto = 0;
    }
    filtro->terminado = 1;
    return status;
}
```
---

##### Observações

1. Não é possível realizar duas varreduras,pois o `page.c` trabalha só com um único arquivo corrente.

2.  Os filtros compartilham o mesmo avaliador,o que pode resultar em sobrescrita de mensagens.

3. O predicado e o filho não são copiados.

4. Não há semântica de `NULL`.

---
#### Execution Plan

É o componente que decide como um SELECT será executado. Ele analisa o WHERE,estima o custos,escolhe o método e o executa como um iterador. Ao fim,ele demonstra a decisão,o motivo e os custos. 

A decisão afeta só o desempenho. Tanto o Table quanto o Index Scan devolvem as mesmas linhas,na mesma ordem,pois o Index reavalia o WHERE completo.

O Execution Plan não duplica a lógica dos vizinhos. Pecorrer a árvore e as folhas continua sendo trabalho do Index Scan e do Table Scan.

O Execution Plan possuí as seguintes estruturas:

1. `MetodoAcesso`: dispõe as opções de realizar a varredura pela tabela ou pelo índice

``` c
typedef enum {
    ACESSO_TABLE_SCAN,
    ACESSO_INDEX_SCAN
} MetodoAcesso;

``` 

---

2. `MotivoEscolha`: diz o porquê do método ter sido escolhido

``` c
typedef enum {
    MOTIVO_SEM_WHERE,                   /* nada a filtrar                          */
    MOTIVO_SEM_PREDICADO_INDEXAVEL,     /* nenhum indice executavel serve ao WHERE */
    MOTIVO_TABELA_VAZIA,
    MOTIVO_FAIXA_VAZIA,                 /* WHERE contraditorio: zero linhas        */
    MOTIVO_BUSCA_PONTUAL,               /* igualdade na chave                      */
    MOTIVO_FORA_DO_DOMINIO,             /* faixa fora das chaves existentes        */
    MOTIVO_INDEX_MAIS_BARATO,
    MOTIVO_TABLE_MAIS_BARATO
} MotivoEscolha;
```
---

3. `EstatisticasTabela`: mostra a altura,as páginas de dados,as folhas e as linhas estimadas,além das chaves mínimas e máximas

``` c
typedef struct {
    int     vazia;              /* 1 = a tabela nao tem nenhuma linha     */
    int     paginas_dados;      /* paginas alocadas, sem a de metadados   */
    int     altura;             /* niveis da raiz ate a folha (>= 1)      */
    int     folhas;             /* estimado (exato se altura == 1)        */
    double  linhas;             /* estimado (exato se altura == 1)        */
    int32_t chave_min;
    int32_t chave_max;
} EstatisticasTabela;
``` 
---

4. `PlanoExecucao`: exibe a decisão incluindo o método,motivo,faixa do índice,estatísticas,seletividade,custos e mensagens de erro

``` c
typedef struct {
    MetodoAcesso       metodo;           /* decisao                              */
    MotivoEscolha      motivo;
    const TabelaCat   *tabela;
    const Comando     *comando;          /* WHERE original                       */

    PlanoIndexScan     indice;           /* melhor faixa de indice (pode nao ser a escolhida) */
    EstatisticasTabela stats;

    int                custos_calculados;/* 0 = decidido por regra, sem estimar  */
    double             selectividade;    /* fracao de linhas na faixa do indice  */
    double             linhas_faixa;     /* linhas estimadas na faixa            */
    double             custo_table_scan;
    double             custo_index_scan;

    char               mensagem[MAX_MESSAGEM];
} PlanoExecucao;
```

---

5. `CursorPlano`: mostra o estado de execução,incluindo operadores abertos,contadores e mensagens de erro

``` c
typedef struct {
    const PlanoExecucao *plano;
    MetodoAcesso         metodo;         /* metodo EFETIVO (pode degradar)        */
    int                  degradado;      /* 1 = Index Scan nao se aplicou         */
    int                  aberto;

    TableScan            table_scan;
    IndexScan            index_scan;
    Avaliador            avaliador;      /* WHERE do Table Scan                   */

    long                 linhas_lidas;       /* tuplas avaliadas contra o WHERE   */
    long                 linhas_descartadas; /* reprovadas pelo WHERE             */
    long                 linhas_emitidas;

    char                 mensagem[MAX_MESSAGEM];
} CursorPlano;
```

O plano (decisão) é separado do cursor(execução). Dessa forma,o mesmo plano pode ser aberto mais de uma vez, e o plano pode ser exibido sem executar nada.

---

As principais funções de Execution Plan são:

1. `plano_criar:` valida o `SELECT` e escolhe o plano

``` c
int plano_criar(PlanoExecucao *plano, Catalogo *cat, const Comando *comando)
{
    if (plano == NULL)
        return -1;
    memset(plano, 0, sizeof *plano);
    plano->metodo           = ACESSO_TABLE_SCAN;     /* opcao segura por padrao */
    plano->custo_index_scan = -1.0;

    /* 1) validar */
    if (cat == NULL || comando == NULL)
        return plano_erro(plano, "plano_criar recebeu argumento NULL");
    if (comando->tipo != CMD_SELECT)
        return plano_erro(plano, "o plano de execucao so se aplica a SELECT");

    const TabelaCat *tabela = catalogo_buscar_tabela(cat, comando->tabela);
    if (tabela == NULL)
        return plano_erro(plano, "tabela '%s' nao existe no catalogo", comando->tabela);
    if (!catalogo_validar_select(cat, comando))
        return plano_erro(plano, "consulta invalida: %s", cat->mensagem);

    plano->tabela  = tabela;
    plano->comando = comando;

    /* 2) sem WHERE: decidido sem tocar no disco */
    if (comando->numero_condicoes == 0) {
        plano->motivo = MOTIVO_SEM_WHERE;
        return 0;
    }

    /* 3) indices do catalogo, operacoes da B+ e melhor faixa (index_scan.c) */
    ListaIndices indices;
    catalogo_listar_indices(cat, tabela, &indices);

    if (!selecionar_arquivo_tabela(cat, tabela))
        return plano_erro(plano, "%s", cat->mensagem);

    BPlusCapacidades capacidades;
    if (bplus_verificar_operacoes(&capacidades) != 0)
        return plano_erro(plano, "arvore B+ de '%s' ilegivel", tabela->nome);

    planejar_index_scan(tabela, comando, &indices, &capacidades, &plano->indice);

    /* 4) nenhum predicado serve ao indice */
    if (!plano->indice.usa_indice) {
        plano->motivo = MOTIVO_SEM_PREDICADO_INDEXAVEL;
        return 0;
    }

    /* 5) contradicao no WHERE: o Index Scan encerra sem ler dados */
    if (plano->indice.vazio) {
        plano->metodo           = ACESSO_INDEX_SCAN;
        plano->motivo           = MOTIVO_FAIXA_VAZIA;
        plano->custo_index_scan = 0.0;      /* decidido por regra: custos nao estimados */
        return 0;
    }

    /* 6) estatisticas */
    if (plano_coletar_estatisticas(&plano->stats) != 0)
        return plano_erro(plano, "nao foi possivel coletar estatisticas de '%s'", tabela->nome);
    if (plano->stats.vazia) {
        plano->motivo = MOTIVO_TABELA_VAZIA;
        return 0;
    }

    /* 7) custo e decisao */
    plano_estimar_custos(plano);
    plano_decidir_por_custo(plano);
    return 0;
}
```

---

2. `plano_abrir`: abre o operador escolhido pelo plano

``` c
int plano_abrir(CursorPlano *c, Catalogo *cat, const PlanoExecucao *plano)
{
    if (c == NULL)
        return -1;
    memset(c, 0, sizeof *c);

    if (cat == NULL || plano == NULL || plano->tabela == NULL || plano->comando == NULL)
        return cursor_erro(c, "plano_abrir recebeu plano ou argumento invalido");

    c->plano  = plano;
    c->metodo = plano->metodo;
    iniciar_avaliador(&c->avaliador);

    if (c->metodo == ACESSO_INDEX_SCAN) {
        int r = index_scan_abrir(&c->index_scan, cat, plano->comando);
        if (r < 0)
            return cursor_erro(c, "nao foi possivel abrir o Index Scan em '%s'", plano->tabela->nome);
        if (r == INDEX_SCAN_NAO_APLICAVEL) {        /* nada foi aberto: cai no Table Scan */
            c->metodo    = ACESSO_TABLE_SCAN;
            c->degradado = 1;
        }
    }

    if (c->metodo == ACESSO_TABLE_SCAN) {
        if (table_scan_abrir(&c->table_scan, cat, plano->tabela->nome) != 0)
            return cursor_erro(c, "nao foi possivel abrir o Table Scan de '%s'", plano->tabela->nome);
    }

    c->aberto = 1;
    return 0;
}
```
---

3. `plano_next`: entrega a próxima linha que satisfaça o `WHERE` completo,em ordem crescente

``` c
int plano_next(CursorPlano *c, Row *saida)
{
    if (c == NULL || saida == NULL) {
        fprintf(stderr, "Erro: plano_next recebeu argumento NULL\n");
        return -1;
    }
    if (!c->aberto)
        return cursor_erro(c, "plano_next chamado em cursor nao aberto");

    if (c->metodo == ACESSO_INDEX_SCAN) {
        int r = index_scan_next(&c->index_scan, saida);      /* ja reavalia o WHERE */

        c->linhas_lidas       = c->index_scan.registros_lidos;
        c->linhas_descartadas = c->index_scan.descartadas;
        if (r < 0)
            return cursor_erro(c, "falha durante o Index Scan");
        if (r == 1)
            c->linhas_emitidas++;
        return r;
    }

    for (;;) {
        int permanece = 0;
        int r = table_scan_next(&c->table_scan, saida);

        if (r < 0)
            return cursor_erro(c, "falha durante o Table Scan");
        if (r == 0)
            return 0;
        c->linhas_lidas++;

        /* erro de avaliacao nunca vira "falso" em silencio */
        if (linha_permanece_where(&c->avaliador, c->plano->comando, saida, &permanece) != 0)
            return cursor_erro(c, "WHERE: %s", c->avaliador.mensagem);

        if (permanece) {
            c->linhas_emitidas++;
            return 1;
        }
        c->linhas_descartadas++;
    }
}
```

---

4. `plano_fechar`:  fecha o operador e libera os pins de cache

``` c
int plano_fechar(CursorPlano *c)
{
    int status = 0;

    if (c == NULL)
        return -1;
    if (c->aberto) {
        status = (c->metodo == ACESSO_INDEX_SCAN) ? index_scan_fechar(&c->index_scan)
                                                  : table_scan_fechar(&c->table_scan);
        c->aberto = 0;
    }
    return status;
}
``` 

---

Os parâmetros do modelo de custo ficam no topo como constantes,sendo ajustados sem tocar a lógica. O `PLANO_CUSTO_PAGINA` vale 1 e representa o custo de ler uma página. O `PLANO_CUSTO_TUPLA` vale 0,01 e representa o custo de avaliar o `WHERE`.

---
##### Observações

1. Só pode haver **um cursor por vez**. Não é possível abrir outra varredura entre `plano_abrir` e `plano_fechar`. Desse modo,não há concorrência entre consultas.

2. A distribuição é **uniforme.** A seletividade supõe chaves espalhadas entre o mínimo e o máximo. Sendo assim,chaves muito agrupadas ou com grandes vazios enganam a estimativa

3. O planejamento faz uma **leitura fria**. O plano_abrir reinicia o cache e as páginas são relidas na execução. Isso gera uma sobrecarga de leituras

