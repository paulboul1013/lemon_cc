#!/usr/bin/env python3
"""Exercise structures and unions, including System V interop with gcc, through the compiler CLI."""
import argparse
from pathlib import Path
import subprocess
import tempfile
import unittest

# name, keyword, members as (type, member name, array length or None)
ABI_CASES = [
    ('char3', 'struct', [('char', 'c', 3)]),                                # [INTEGER], 3 bytes
    ('char5', 'struct', [('char', 'c', 5)]),                                # [INTEGER], 5 bytes
    ('char6', 'struct', [('char', 'c', 6)]),                                # [INTEGER], 6 bytes
    ('char7', 'struct', [('char', 'c', 7)]),                                # [INTEGER], 7 bytes
    ('one_int', 'struct', [('int', 'i', None)]),                            # [INTEGER], 4 bytes
    ('one_double', 'struct', [('double', 'd', None)]),                      # [SSE]
    ('double_char', 'struct', [('double', 'd', None), ('char', 'c', None)]),  # [SSE, INTEGER]
    ('int_double', 'struct', [('int', 'i', None), ('double', 'd', None)]),  # [INTEGER, SSE]
    ('two_doubles', 'struct', [('double', 'a', None), ('double', 'b', 1)]),  # [SSE, SSE]
    ('ints12', 'struct', [('int', 'i', 3)]),                                # [INTEGER, INTEGER], 12 bytes
    ('char13', 'struct', [('char', 'c', 13)]),                              # [INTEGER, INTEGER], 5-byte tail
    ('long_int', 'struct', [('long', 'l', None), ('int', 'i', None)]),      # [INTEGER, INTEGER]
    ('big', 'struct', [('double', 'd', None), ('long', 'l', None), ('char', 'c', 9)]),  # MEMORY, 32 bytes
    ('char19', 'struct', [('char', 'c', 19)]),                              # MEMORY, 3-byte tail
    ('union_int_double', 'union', [('double', 'd', None), ('int', 'i', None)]),  # [INTEGER]
    ('union_doubles', 'union', [('double', 'd', None), ('double', 'e', None)]),  # [SSE]
    ('union_char10', 'union', [('char', 'c', 10), ('double', 'd', None)]),  # [INTEGER, INTEGER]
    ('union_big', 'union', [('char', 'c', 20), ('long', 'l', None)]),       # MEMORY
]


def element_value(ctype, index):
    return {
        'char': f'(char) (seed + {index})',
        'int': f'seed * 3 + {index}',
        'long': f'seed * 100000000000l + {index}',
        'double': f'seed + 0.25 + {index}',
    }[ctype]


def member_elements(keyword, members):
    # a union only holds its first member
    for ctype, name, count in members[:1] if keyword == 'union' else members:
        if count is None:
            yield ctype, name, 0
        else:
            for i in range(count):
                yield ctype, f'{name}[{i}]', i


def abi_declarations():
    lines = []
    for name, keyword, members in ABI_CASES:
        body = ' '.join(f'{t} {m}' + (f'[{n}]' if n else '') + ';' for t, m, n in members)
        lines.append(f'{keyword} {name} {{ {body} }};')
        for side in ('gcc', 'lemon'):
            lines.append(f'{keyword} {name} {side}_make_{name}(int seed);')
            lines.append(f'int {side}_check_{name}({keyword} {name} x, int seed);')
        lines.append(f'int gcc_roundtrip_{name}(int seed);')
    return '\n'.join(lines) + '\n'


def abi_functions(side):
    lines = []
    for name, keyword, members in ABI_CASES:
        elements = list(member_elements(keyword, members))
        sets = ' '.join(f'x.{m} = {element_value(t, i)};' for t, m, i in elements)
        checks = ' '.join(f'if (x.{m} != {element_value(t, i)}) return 0;' for t, m, i in elements)
        lines.append(f'{keyword} {name} {side}_make_{name}(int seed) {{ {keyword} {name} x; {sets} return x; }}')
        lines.append(f'int {side}_check_{name}({keyword} {name} x, int seed) {{ {checks} return 1; }}')
        if side == 'gcc':
            lines.append(f'int gcc_roundtrip_{name}(int seed) {{ return lemon_check_{name}(gcc_make_{name}(seed), seed)'
                         f' && gcc_check_{name}(lemon_make_{name}(seed + 1), seed + 1); }}')
    return '\n'.join(lines) + '\n'


def abi_main():
    lines = ['int main(void) {']
    for number, (name, _, _) in enumerate(ABI_CASES):
        base = number * 3
        lines.append(f'    if (!lemon_check_{name}(gcc_make_{name}(7), 7)) return {base + 1};')
        lines.append(f'    if (!gcc_check_{name}(lemon_make_{name}(9), 9)) return {base + 2};')
        lines.append(f'    if (!gcc_roundtrip_{name}(11)) return {base + 3};')
    lines.append('    return 0;\n}')
    return '\n'.join(lines) + '\n'


class Chapter18(unittest.TestCase):
    compiler = None

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix='lemon-ch18-')
        self.addCleanup(self.directory.cleanup)
        self.dir = Path(self.directory.name)

    def write(self, name, source):
        path = self.dir / name
        path.write_text(source)
        return path

    def run_lemon(self, *args):
        return subprocess.run([str(self.compiler), *map(str, args)], capture_output=True, text=True, timeout=20)

    def run_binary(self, path):
        return subprocess.run([str(path)], capture_output=True, timeout=5)

    def compile_and_run(self, source):
        path = self.write('case.c', source)
        result = self.run_lemon(path)
        self.assertEqual(result.returncode, 0, result.stderr)
        return self.run_binary(path.with_suffix('')).returncode

    def runs_zero(self, source):
        self.assertEqual(self.compile_and_run(source), 0)

    def same_as_gcc(self, source):
        expected_path = self.write('expected.c', source)
        binary = self.dir / 'expected'
        subprocess.run(['gcc', '-w', '-o', str(binary), str(expected_path)], check=True)
        expected = self.run_binary(binary).returncode
        self.assertEqual(self.compile_and_run(source), expected)
        return expected

    def link_with_gcc(self, lemon_source, gcc_source):
        """Compile lemon_source with lemon_cc and gcc_source with gcc, link, return the exit code."""
        lemon_path = self.write('lemon_side.c', lemon_source)
        gcc_path = self.write('gcc_side.c', gcc_source)
        result = self.run_lemon('-c', lemon_path)
        self.assertEqual(result.returncode, 0, result.stderr)
        gcc_object = self.dir / 'gcc_side.o'
        subprocess.run(['gcc', '-w', '-c', '-o', str(gcc_object), str(gcc_path)], check=True)
        binary = self.dir / 'linked'
        subprocess.run(['gcc', '-o', str(binary), str(lemon_path.with_suffix('.o')), str(gcc_object)], check=True)
        return self.run_binary(binary).returncode

    def rejects(self, source, error='Type Error:', stage='--validate'):
        path = self.write('case.c', source)
        result = self.run_lemon(stage, path)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(error, result.stderr)

    def test_every_eightbyte_class_mix_passes_and_returns_by_value_with_gcc(self):
        declarations = abi_declarations()
        exit_code = self.link_with_gcc(declarations + abi_functions('lemon') + abi_main(),
                                       declarations + abi_functions('gcc'))
        if exit_code:
            name = ABI_CASES[(exit_code - 1) // 3][0]
            direction = ['gcc returns to lemon', 'lemon passes to gcc', 'gcc calls lemon'][(exit_code - 1) % 3]
            self.fail(f'{name}: {direction} lost data')

    def test_irregular_eightbyte_is_not_read_past_the_end_of_the_object(self):
        # The global ends exactly at a page boundary with nothing mapped after it, so
        # loading a 3/5/6/7-byte tail with one wider mov faults instead of passing.
        for size in (3, 5, 6, 7, 11):
            with self.subTest(size=size):
                struct = f'struct edge {{ char c[{size}]; }};\n'
                lemon_path = self.write('lemon_side.c', struct + (
                    'extern struct edge edge;\n'
                    'int consume(struct edge s);\n'
                    'int main(void) { return consume(edge); }\n'))
                gcc_path = self.write('gcc_side.c', struct + (
                    f'__attribute__((section(".edge"))) struct edge edge = {{{{{", ".join(map(str, range(1, size + 1)))}}}}};\n'
                    'int consume(struct edge s) {\n'
                    '    for (int i = 0; i < (int) sizeof s.c; i++) if (s.c[i] != i + 1) return 1;\n'
                    '    return 0;\n'
                    '}\n'))
                result = self.run_lemon('-c', lemon_path)
                self.assertEqual(result.returncode, 0, result.stderr)
                binary = self.dir / 'edge'
                subprocess.run(['gcc', '-w', '-no-pie', '-o', str(binary), str(lemon_path.with_suffix('.o')),
                                str(gcc_path), f'-Wl,--section-start=.edge={0x20001000 - size:#x}'], check=True)
                self.assertEqual(self.run_binary(binary).returncode, 0)

    def test_struct_that_does_not_fit_remaining_registers_goes_on_stack(self):
        declarations = """
            struct two_longs { long a; long b; };
            struct two_doubles { double a; double b; };
            int gcc_ints(int i0, int i1, int i2, int i3, int i4, struct two_longs s, int i5);
            int lemon_ints(int i0, int i1, int i2, int i3, int i4, struct two_longs s, int i5);
            int gcc_doubles(double d0, double d1, double d2, double d3, double d4, double d5, double d6,
                            struct two_doubles s, double d7);
            int lemon_doubles(double d0, double d1, double d2, double d3, double d4, double d5, double d6,
                              struct two_doubles s, double d7);
            int gcc_calls_lemon(void);
        """
        bodies = """
            int {side}_ints(int i0, int i1, int i2, int i3, int i4, struct two_longs s, int i5) {
                return i0 == 0 && i1 == 1 && i2 == 2 && i3 == 3 && i4 == 4 && s.a == 50 && s.b == 60 && i5 == 5;
            }
            int {side}_doubles(double d0, double d1, double d2, double d3, double d4, double d5, double d6,
                               struct two_doubles s, double d7) {
                return d0 == 0.5 && d1 == 1.5 && d2 == 2.5 && d3 == 3.5 && d4 == 4.5 && d5 == 5.5 && d6 == 6.5
                    && s.a == 7.25 && s.b == 8.25 && d7 == 9.5;
            }
        """
        calls = """
            struct two_longs l = {50, 60};
            struct two_doubles d = {7.25, 8.25};
            if (!{callee}_ints(0, 1, 2, 3, 4, l, 5)) return 1;
            if (!{callee}_doubles(0.5, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, d, 9.5)) return 2;
        """
        lemon = (declarations + bodies.replace('{side}', 'lemon')
                 + 'int main(void) {' + calls.replace('{callee}', 'gcc')
                 + 'if (!gcc_calls_lemon()) return 3; return 0; }')
        gcc = (declarations + bodies.replace('{side}', 'gcc')
               + 'int gcc_calls_lemon(void) {' + calls.replace('{callee}', 'lemon') + 'return 1; }')
        self.assertEqual(self.link_with_gcc(lemon, gcc), 0)

    def test_memory_return_uses_hidden_rdi_and_shifts_integer_arguments(self):
        declarations = """
            struct big { long a; long b; long c; };
            struct big gcc_big(int a, int b, int c, int d, int e, int f, double x);
            struct big lemon_big(int a, int b, int c, int d, int e, int f, double x);
            int gcc_calls_lemon(void);
        """
        body = """
            struct big {side}_big(int a, int b, int c, int d, int e, int f, double x) {
                struct big result = {a * 100000 + b * 10000 + c * 1000 + d * 100 + e * 10 + f, (long) x, f};
                return result;
            }
        """
        check = """
            struct big r = {callee}_big(1, 2, 3, 4, 5, 6, 7.0);
            if (r.a != 123456 || r.b != 7 || r.c != 6) return 0;
        """
        lemon = (declarations + body.replace('{side}', 'lemon')
                 + 'int check(void) {' + check.replace('{callee}', 'gcc') + 'return 1; }'
                 + 'int main(void) { if (!check()) return 1; if (!gcc_calls_lemon()) return 2; return 0; }')
        gcc = (declarations + body.replace('{side}', 'gcc')
               + 'int gcc_calls_lemon(void) {' + check.replace('{callee}', 'lemon') + 'return 1; }')
        self.assertEqual(self.link_with_gcc(lemon, gcc), 0)

    def test_static_struct_padding_is_zeroed(self):
        declarations = """
            struct padded { char c; long l; char d; int i; double x; char tail[3]; };
            struct outer { char c; struct padded inner; char z; };
        """
        lemon = declarations + """
            struct padded global_padded = {'a', 5, 'b', 7, 2.5, "xy"};
            struct outer global_outer = {'o', {'c'}};
            struct padded *local_static(void) {
                static struct padded p = {'q', -1};
                return &p;
            }
            int gcc_check(void);
            int main(void) { return gcc_check(); }
        """
        gcc = declarations + """
            #include <string.h>
            extern struct padded global_padded;
            extern struct outer global_outer;
            struct padded *local_static(void);
            int gcc_check(void) {
                struct padded p; struct outer o; struct padded q;
                memset(&p, 0, sizeof p); memset(&o, 0, sizeof o); memset(&q, 0, sizeof q);
                p.c = 'a'; p.l = 5; p.d = 'b'; p.i = 7; p.x = 2.5; p.tail[0] = 'x'; p.tail[1] = 'y';
                o.c = 'o'; o.inner.c = 'c';
                q.c = 'q'; q.l = -1;
                if (memcmp(&p, &global_padded, sizeof p)) return 1;
                if (memcmp(&o, &global_outer, sizeof o)) return 2;
                if (memcmp(&q, local_static(), sizeof q)) return 3;
                return 0;
            }
        """
        self.assertEqual(self.link_with_gcc(lemon, gcc), 0)

    def test_nested_member_offsets_match_gcc(self):
        self.same_as_gcc("""
            struct inner { char c; int i; double d[2]; };
            struct middle { char tag; struct inner in; long l; };
            struct outer { int n; struct middle m[2]; };
            int main(void) {
                struct outer s = {1, {{'a', {'b', 2, {1.5, 2.5}}, 3}, {'c', {'d', 4, {3.5, 4.5}}, 5}}};
                struct outer *p = &s;
                char *base = (char *) &s;
                long offset = (char *) &s.m[1].in.d[1] - base;
                long offset2 = (char *) &p->m[0].in.i - base;
                int *ip = &s.m[1].in.i;
                *ip = *ip + 10;
                p->m[0].in.c = 'z';
                s.m[1].in.d[0] = p->m[1].in.d[1] * 2;
                return (int) (offset + offset2 * 3 + s.m[1].in.i + p->m[0].in.c + s.m[1].in.d[0]
                              + sizeof (struct inner) + sizeof (struct outer)) % 256;
            }
        """)

    def test_inner_scope_tag_shadows_outer_type(self):
        self.runs_zero("""
            struct s { int a; };
            struct s outer_var = {5};
            int main(void) {
                if (sizeof (struct s) != 4) return 1;
                {
                    struct s { long l; char c; };
                    struct s inner = {10, 'x'};
                    if (sizeof (struct s) != 16 || sizeof inner != 16) return 2;
                    if (outer_var.a + inner.l != 15) return 3;
                    {
                        struct s;
                        struct s *p = 0;
                        if (p) return 4;
                    }
                }
                return sizeof (struct s) != 4;
            }
        """)
        self.rejects("""
            struct s;
            struct s *ptr1 = 0;
            int main(void) {
                struct s;
                struct s *ptr2 = 0;
                return ptr1 == ptr2;
            }
        """)
        self.rejects('struct s { int a; }; int main(void) { union s x; return 0; }', 'Semantic Error:')
        self.rejects('struct s; union s; int main(void) { return 0; }', 'Semantic Error:')

    def test_union_layout_size_and_by_value_copy(self):
        self.same_as_gcc("""
            union u { char c[13]; long l; double d; };
            struct holder { char tag; union u value; };
            union u pass(union u x) { x.c[12] = x.c[12] + 1; return x; }
            int main(void) {
                union u a = {"abcdefghijkl"};
                union u b = pass(a);
                struct holder h = {'h', {"zz"}};
                return (int) (sizeof (union u) + sizeof (struct holder) * 2 + b.c[12] + b.c[3]
                              + (char *) &h.value - (char *) &h + h.value.c[1]) % 256;
            }
        """)

    def test_self_including_file_fails_cleanly(self):
        path = self.write('self.c', '#include "self.c"\nint main(void) { return 0; }\n')
        result = self.run_lemon('--lex', path)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn('Lexer Error: #include nested too deeply', result.stderr)

    def test_dot_followed_by_digits_is_a_bad_constant(self):
        self.rejects('struct s { int a; }; int main(void) { struct s x; return x.100u; }', 'Lexer Error:', '--lex')

    def test_member_arrays_of_non_lvalues_decay_but_have_no_address(self):
        self.runs_zero("""
            struct s { int arr[3]; };
            struct s f(void) { struct s result = {{1, 2, 3}}; return result; }
            int main(void) { return !(f().arr[0] == 1 && f().arr[2] == 3); }
        """)
        self.rejects("""
            struct s { int arr[3]; };
            struct s f(void);
            int main(void) { int (*p)[3] = &(f().arr); return 0; }
        """)
        self.rejects("""
            struct s { int a; };
            struct s f(void);
            int main(void) { f().a = 3; return 0; }
        """)

    def test_incomplete_struct_only_has_its_address_taken(self):
        self.runs_zero("""
            struct s;
            extern struct s incomplete;
            int main(void) {
                struct s *ptr = &incomplete;
                struct s *another = &*ptr;
                return another != ptr;
            }
            struct s { int a; };
            struct s incomplete = {3};
        """)
        sources = [
            'struct s; extern struct s x; int main(void) { (void) x; return 0; }',
            'struct s; extern struct s *p; int main(void) { *p; return 0; }',
            'struct s; struct s x;',
            'struct s; int main(void) { struct s x; return 0; }',
            'struct s; int f(struct s x) { return 0; }',
            'struct s; struct s f(void) { struct s *p = 0; return *p; }',
            'struct s; struct t { struct s member; };',
            'struct s; struct s arr[2];',
            'struct s; extern struct s *p; int main(void) { return p + 1 == p; }',
        ]
        for source in sources:
            with self.subTest(source=source):
                self.rejects(source)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('compiler', type=Path)
    args, rest = parser.parse_known_args()
    Chapter18.compiler = args.compiler.resolve()
    unittest.main(argv=['ch18_regressions.py'] + rest)
