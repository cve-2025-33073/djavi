# Djavi — Gramática resumida

Notação EBNF simplificada da versão 0.1.0.

```ebnf
Program     = { GroupFile | TopDecl } EOF ;

GroupFile   = "group" QName ( ";" | "{" { TopDecl } "}" ) ;
QName       = Ident { "." Ident } ;

TopDecl     = Type Ident ( "(" [ Params ] ")" ( Block | ";" )
                         | [ "=" Expr ] ";" ) ;

Params      = Param { "," Param } ;
Param       = [ "global" ] Type Ident [ "=" Expr ] ;

Type        = TypeName { "[" "]" } ;
TypeName    = "void" | "bool" | "char" | "byte" | "ubyte" | "short"
            | "ushort" | "int" | "uint" | "long" | "ulong" | "float"
            | "double" | "real" | "string" | "size_t" | "auto"
            | "int8" | "int16" | "int32" | "int64"
            | "uint8" | "uint16" | "uint32" | "uint64"
            | "float32" | "float64"
            | Ident ;                     (* tipo definido pelo usuário *)

Stmt        = Block
            | ";"                         (* comando vazio *)
            | "nops" ";"
            | "if" "(" Expr ")" Stmt [ "else" Stmt ]
            | "while" "(" Expr ")" Stmt
            | "do" Stmt "while" "(" Expr ")" ";"
            | "for" "(" [ ForInit ] ";" [ Expr ] ";" [ Expr ] ")" Stmt
            | "foreach" "(" [ "global" ] [ Type ] Ident ";" Expr ")" Stmt
            | "switch" "(" Expr ")" "{" { SwitchCase } "}"
            | "return" [ Expr ] ";"
            | "break" ";"
            | "continue" ";"
            | "{" { Stmt } "}"
            | VarDecl
            | Expr ";" ;

ForInit     = VarDeclNoSemi | Expr ;
VarDecl     = Type Ident [ "=" Expr ] ";" ;
VarDeclNoSemi = Type Ident [ "=" Expr ] ;

Block       = "{" { Stmt } "}" ;

SwitchCase  = ( "case" Expr ":" | "default" ":" ) { Stmt } ;
            (* os comandos param ao encontrar o proximo case/default/} *)

(* Expressões, da menor para a maior precedência *)
Expr        = Assignment ;
Assignment  = Ternary [ AssignOp Assignment ] ;
Ternary     = Or [ "?" Expr ":" Expr ] ;
Or          = And { "||" And } ;
And         = BitOr { "&&" BitOr } ;
BitOr       = BitXor { "|" BitXor } ;
BitXor      = BitAnd { "^" BitAnd } ;
BitAnd      = Equality { "&" Equality } ;
Equality    = Relational { ( "==" | "!=" ) Relational } ;
Relational  = Shift { ( "<" | ">" | "<=" | ">=" ) Shift } ;
Shift       = Additive { ( "<<" | ">>" ) Additive } ;
Additive    = Multiplicative { ( "+" | "-" | "~" ) Multiplicative } ;
Multiplicative = Unary { ( "*" | "/" | "%" ) Unary } ;
Unary       = ( "!" | "-" | "+" | "~" | "++" | "--" ) Unary
            | Postfix ;
Postfix     = Primary { "(" [ Args ] ")"
                      | "[" Expr "]"
                      | "." Ident
                      | "++" | "--" } ;
Primary     = IntLit | FloatLit | StringLit | CharLit
            | "true" | "false" | "null"
            | Ident
            | "__time__" | "__os__" | "__cpu__" | "__file__" | "__line__"
            | "(" Expr ")"
            | "[" [ Expr { "," Expr } ] "]" ;   (* literal de vetor *)

Args        = Expr { "," Expr } ;
AssignOp    = "=" | "+=" | "-=" | "*=" | "/=" | "%="
            | "&=" | "|=" | "^=" | "<<=" | ">>=" | "~=" ;
```

## Observações

- `~` binário concatena textos. `~` unário é o complemento bit a bit.
- `[1, 2, 3]` é um literal de vetor, usado principalmente em inicializações:
  `int[] v = [1, 2, 3];`
- Textos entre aspas duplas podem conter interpolação `{$expr}` e o escape
  `\{` para desligá-la.
- Comentários: `// ...`, `/* ... */` e `/+ ... +/` (aninhado).
- `assert(expr)` é reconhecido na chamada e vira uma verificação de
  segurança em tempo de execução.
- `group` e `group nome { ... }` criam namespaces; `main` fica no escopo
  global.
