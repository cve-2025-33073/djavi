# Djavi — Gramática resumida

Notação EBNF simplificada da versão 0.10.0.

```ebnf
Program     = { ImportDecl | AliasDecl | GroupFile | TopDecl } EOF ;

ImportDecl  = "import" [ Ident "=" ] QName [ "." "*" ]
              [ ":" Ident { "," Ident } ] ";" ;
AliasDecl   = "alias" Ident "=" AliasType ";" ;
AliasType   = Type
            | "Typedef" "!" AliasType
            | "Typedef" "!" "(" AliasType { "," Expr } ")" ;
GroupFile   = "group" QName ( ";" | "{" { TopDecl } "}" ) ;
QName       = Ident { "." Ident } ;

TopDecl       = ClassDecl | InterfaceDecl
              | [ Annotation ] FuncDecl | [ Annotation ] GlobalVarDecl ;
FuncDecl      = Type Ident "(" [ Params ] ")" ( Block | ";" ) ;
GlobalVarDecl = Type Ident [ "=" Expr ] ";" ;
Annotation    = "@" Ident ;  (* Ident aqui usa somente letras *)

ClassDecl     = "class" Ident [ ":" Ident { "," Ident } ] "{" { ClassMember } "}" ;
InterfaceDecl = "interface" Ident "{" { InterfaceMethod } "}" ;
ClassMember   = [ Annotation ] [ "override" ] ( CtorDecl | MethodDecl )
              | FieldDecl ;
CtorDecl      = "this" "(" [ Params ] ")" Block ;
MethodDecl    = Type Ident "(" [ Params ] ")" ( Block | ";" ) ;
FieldDecl     = Type Ident [ "=" Expr ] ";" ;
InterfaceMethod = Type Ident "(" [ Params ] ")" ";" ;

Params      = Param { "," Param } ;
Param       = [ "global" ] Type Ident [ "=" Expr ] ;

Type        = TypeName [ "[" Type "]" ] { "[" "]" } ;
TypeName    = "void" | "bool" | "char" | "byte" | "ubyte" | "short"
            | "ushort" | "int" | "uint" | "long" | "ulong" | "float"
            | "double" | "real" | "string" | "json" | "size_t" | "auto"
            | "int8" | "int16" | "int32" | "int64"
            | "uint8" | "uint16" | "uint32" | "uint64"
            | "float32" | "float64" | "fifo" | "quantic"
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
            | "try" Block [ "catch" "(" Type Ident ")" Block ]
                          [ "finally" Block ]
            | "throw" Expr ";"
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
Relational  = Shift { ( "<" | ">" | "<=" | ">=" | "in" ) Shift } ;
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
            | "true" | "false" | "null" | "all"
            | "new" Ident { "." Ident } "(" [ Args ] ")"
            | "this" | "super"
            | Ident
            | "__time__" | "__os__" | "__cpu__" | "__file__" | "__line__"
            | "__me__"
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
- `import a.b;` carrega `a/b.dj` ou todos os `.dj` de `a/b/`.
- `alias Nome = Tipo;` cria outro nome para um tipo. As formas
  `Typedef!Tipo` e `Typedef!(Tipo, valorPadrao, "nome")` são aceitas; os
  metadados do `Typedef` são ignorados.
- `ubyte` aceita literais hexadecimais (`0xA4`, `0xFF`) e vetores `ubyte[]`.
- `new TcpSocket(...)`, `File(...)`, `TcpSocket(...)` e `Exception(...)` criam
  os objetos embutidos documentados em [`biblioteca.md`](biblioteca.md).
