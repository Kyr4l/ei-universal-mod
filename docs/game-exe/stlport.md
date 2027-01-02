# STLport and the other libraries in game.exe

This page describes the C++ libraries that are linked into game.exe and the memory layouts they leave in the code. The
exe is built with MSVC 6.0. It links STLport 4.x (the C++ containers and strings) and MFC 6 (the Microsoft framework)
statically. STLport classes have RTTI names of the form `.?AV...@stlport@@`. Knowing these layouts helps to recognise
a container inside a game class. The game classes themselves are in [classes.md](classes.md) and
[hierarchy.md](hierarchy.md). See the [glossary](STYLE.md#glossary) for STLport, MFC and the other terms.

## MFC

- MFC 6 is linked in the range 0x6E0000..0x70E000. It holds CString, CArchive, CMemFile, the CDC / CGdiObject wrappers,
  CWnd, CWinThread / AfxBeginThread, AfxMessageBox and the thread state and module state code.
- No CWinApp is ever constructed. `CWinApp::CWinApp` 0x70D654 has no caller [V].
- No CArchive is ever constructed. `CArchive::CArchive` 0x7086C0 is unused [V].
- MFC threads do run [V]:
  - `CSoundManager::Open` and `CSoftCursor::Start` call the worker-thread `AfxBeginThread` 0x7022A0.
  - So `CWinThread::CreateThread` 0x7024B4, `_AfxThreadEntry` 0x70215D and `AfxEndThread` 0x702380 are live code.
- No `CPtrArray` is ever constructed. Only the dead `CArchive::MapObject` builds one [V].
- No `CPtrList` is ever constructed [V].

The vtables of the MFC array classes [V]:

| class | vtable |
|---|---|
| CStringArray | 0x745F5C |
| CWordArray | 0x745F78 |
| CDWordArray | 0x7464B8 |
| CByteArray | 0x746560 |
| CUIntArray | 0x7467A0 |
| CPtrArray | 0x746FB0 |

## The streams are not STLport

The 8 log streams (g_0x7C55A8..g_0x7C5810, LogStream vtable 0x740034) and the net log g_0x79B91C use the classic
Microsoft iostream library. Each one is an `ostream` over a subclass of `streambuf` [V]. Their constructors and
operators are at 0x6FC0B0..0x6FD013 [V].

The `ios` object is 0x50 bytes [V]:

| offset | field |
|---|---|
| +4 | bp |
| +8 | state |
| +0x20 | x_tie |
| +0x24 | x_flags |
| +0x28 | precision |
| +0x2C | fill |
| +0x30 | width |
| +0x34 / +0x38 | lock |

The `streambuf` object is 0x4C bytes [V]:

| offset | field |
|---|---|
| +0x10 .. +0x2C | base .. egptr |
| +0x30 / +0x34 | lock |

## STLport container layouts

Every container below appears inline in classes. So its layout is the class layout at that offset. The sizes are for
x86-32.

| STLport 4.x type | size | layout (offsets from the member) |
|---|---|---|
| `string` (`basic_string<char>`) | 12 | +0 `_M_start` (char*). +4 `_M_finish` (char*, points at the NUL). +8 `_M_end_of_storage` (char*). STLport 4.x has no short-string buffer by default. An empty string has start == finish and 1 byte allocated. |
| `vector<T>` | 12 | +0 `_M_start`, +4 `_M_finish`, +8 `_M_end_of_storage`. The size is (finish - start) / sizeof(T). When it grows (`_M_insert_overflow`, for example 0x408060), the new capacity is size + max(size, n) [V]. |
| `list<T>` | 4 | +0 `_M_node`: points to the sentinel node. A node is +0 next, +4 prev, +8 data. In an empty list node->next == node. |
| `slist<T>` | 4 | +0 pointer to the head node (`_M_head._M_next`). |
| `deque<T>` | 32 | +0 map (T**), +4 map_size, +8 start iterator {cur, first, last, node} (16 bytes), +24 finish iterator (16 bytes). With the iterators the total is 40: check it at each use. |
| `map` / `set` / `multimap` (`_Rb_tree`) | 8 | +0 `_M_header`: points to the header node (color, parent = root, left = leftmost, right = rightmost; the value is unused). +4 `_M_node_count`. A node is +0 color (int), +4 parent, +8 left, +12 right, +16 value (the key, then the mapped value). |
| `hash_map` / `hash_set` (`hashtable`) | 20 | +0 hasher and equal (empty: 0 or 1 bytes, padded). Then the `_M_buckets` vector (12 bytes: start, finish, end_of_storage). Then `_M_num_elements` (4 bytes). A node is +0 next, +4 value. |
| `pair<K,V>` | — | K, then V, with natural alignment. |
| `allocator<T>` | 0/1 | Empty. The node allocator is a static class (see below). |

## The node allocator

Every container uses the node allocator (`__node_alloc`) for blocks of 128 bytes or less.

- `_S_chunk_alloc(size, &nobjs)` is at 0x406B70. It has 408 raw callers, because `_S_refill` is inlined into most
  instantiations of `allocate` [V].
  - The out-of-line `_S_refill` is `PoolAlloc_Refill` 0x4060E0 [V].
  - The out-of-line `allocate` is `PoolAlloc` 0x405950 [V].
- Blocks of more than 128 bytes go straight to the MFC `operator new` 0x7005AF and `operator delete` 0x7005D8 [V].
  - `operator new` has 1966 callers. It calls malloc. When malloc fails, it retries through `_afxNewHandler` 0x796E14,
    which is AfxNewHandler 0x70058F. AfxNewHandler throws CMemoryException.
  - `operator delete` calls free.

The globals of the allocator [V]:

| address | name | meaning |
|---|---|---|
| 0x79B224 | `_S_free_list[16]` | the free lists for blocks of 8, 16, ..., 128 bytes |
| 0x79B264 | `_S_heap_size` | |
| 0x79B268 | `_S_start_free` | |
| 0x79B26C | `_S_end_free` | |

Fixed node pools that are seen inline [V]:

- The free list 0x79B228 holds 16-byte nodes: hashtable nodes and `list<dword>` nodes.
- The free list 0x79B22C holds 24-byte nodes: the archive section list.

The hash tables use `__stl_prime_list` 0x73B914 [V]. It holds 28 primes, and 0xFFFFFFFB follows past its end.
`_M_next_size` 0x40AE00 and every `resize` / `_M_initialize_buckets` use it.

An inlined `allocate(n)` looks like this:

```
if (n > 128) malloc(n)
else { list = &free_list[(n-1)>>3]; p = *list; if (p) *list = *p; else p = refill(n) }
```

An inlined `deallocate(p, n)` looks like this:

```
if (n > 128) free(p)
else { *p = *list; *list = p; }
```

## The acks.db template instances

The code for the acks.db records is made of STLport template instances in 0x6E0000..0x6E6000 [V].

- `HashSet_CopyFrom_6E00F0` is hashtable::_M_copy_from.
- `HashSet_Assign_6E14E0` is hashtable::operator=.
- Each record type has its own instances of std::copy (forward), copy_backward, uninitialized_copy / fill_n, and the
  vector operator= / resize / erase / _M_fill_insert / _M_insert_overflow.

The record types and their sizes:

| record type | size |
|---|---|
| AcksAnswer | 0x1C4 |
| AcksCry | 0x5C |
| AcksOther | 0x38 |
| AcksLine | 0x28: {weight, 3 strings} |
| AcksLine2C | 0x2C |

## Idioms that give the class away

- A `string` member is written through a triple `_M_start.._M_end_of_storage`.
- A `vector<CUnit*>` is walked with `for (p = start; p != finish; p += 4)`.
- A `map` lookup starts at `node = header->parent` and goes down with `key < node->value` tests.
- A destructor that frees `_M_start` with the size `(end_of_storage - start)` is the destructor of a vector or string
  member.

## Reference

The STLport 4.0 / 4.5 sources are public: `stl/_string.h`, `_vector.h`, `_list.h`, `_tree.h`, `_hashtable.h`,
`_alloc.h`, `_alloc.c`. The game uses the 2000-2001 version that was shipped with MSVC 6 projects.

## What is not known

- The exact size of `deque<T>`: the table gives 32, but the members add up to 40. Check it at each use.

## Corrections to earlier notes

| wrong | right |
|---|---|
| the method names of CUIntArray and CPtrArray | they were swapped; the vtables are CUIntArray 0x7467A0, CPtrArray 0x746FB0 |
| the `*_CopyBackward` names of the acks.db template instances | these functions are forward copies |
| `operator new` 0x7005AF and `operator delete` 0x7005D8 were named malloc / free | they are the MFC `operator new` / `operator delete` |
