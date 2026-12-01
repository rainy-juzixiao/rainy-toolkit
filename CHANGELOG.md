# Changelog

## [2.0.0](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v1.2.0...v2.0.0) (2026-12-01)


### ⚠ BREAKING CHANGES

* **exceptions:** Removed decay_t wrapper when constructing exception objects in exception_handler function, now using Except directly.

### Features

* add bitwise functors and identity to functional ([ce6636e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ce6636e5d496c4ca26dcdec6c25f081688dfb13c))
* add common_type type trait ([f659fab](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f659fab1788ff84939957a363789c360061a5b52))
* Add deduction guides for tuple construction ([91f0f1d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/91f0f1ddab1d163c81ae3a3196b9000a7ab886e0))
* add foundation container any ([9cd772b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/9cd772bef74b76591e648827fc1df771f79f2c72))
* add simd core module ([4151de6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4151de68efad94b6f311b90d71b7db4485ca2b7a))
* add simd math functions ([3a97b43](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3a97b43351c89d573a531c61451b9b13b388359b))
* add uninitialized memory algorithm helpers ([56396c4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/56396c4460edc71a681d48f6fb914c598b850a1b))
* add willow document core ([3da4eb1](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3da4eb1bafe6dd0f9944581e843fa5a050e7cd83))
* add willow json implementation ([999cf4b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/999cf4b7fe77ec55f5d73eef7cf9d4085ed21d06))
* add willow json5 implementation ([c8c1db1](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c8c1db1e81d0b759fc8c5d21775b0a6222497d25))
* add willow stream adapters ([3dee1dd](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3dee1dd8d0efba285ac56065a4f38cdf32afaff1))
* add willow yaml implementation ([645c909](https://github.com/rainy-juzixiao/rainy-toolkit/commit/645c9091f36380fd50751f2c41dbb483eeac9bc9))
* Added compare operator for shared_ptr ([dd9318e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/dd9318ed49001513b26e25e52d9d249f750204ae))
* Added export for enumeration.hpp ([84bc359](https://github.com/rainy-juzixiao/rainy-toolkit/commit/84bc3592e2abe32293d4dd4cd015f8776dcd291e))
* Added full-documentation for core files. ([a8c345b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a8c345b30c7fcecd378bdcfaf0a9ae67194b332f))
* Added full-documentation for some files. ([949568e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/949568e74b35fca2783473f631c55de57954a0b6))
* Added marco for avoid generate some function documentation. ([3f94c55](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3f94c55510cc2a6689b63dc00ad164ba48b5aa34))
* Added pred edition for equal algo ([1bf3720](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1bf37209617fd516af960ed38f826813c71d4d16))
* Added recycling_allocator and test case. ([ce853e7](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ce853e75287ec94bdc15890055e1402a411fd8fe))
* Added shared_ptr and test case. ([450f793](https://github.com/rainy-juzixiao/rainy-toolkit/commit/450f7938591525e96a3569c0be379a684cd1d176))
* Added stop_token and test case ([b50562a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b50562a7147ac8909ab1eb106c8f3d6d07345a11))
* Added tss_ptr and test case also added thread_context. ([e1e10d6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e1e10d66c9b6b2afcc1c34019453252331c540bf))
* Added tuple_like.hpp and tuple_like.cc and marco_gen.hpp ([486c3b5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/486c3b50020347adcbe057705eb41dd8d1f31a74))
* **algorithm,views:** Add binary search operations ([fba5fb0](https://github.com/rainy-juzixiao/rainy-toolkit/commit/fba5fb05eb5baffe4d7db7817d307759ed75d5e3))
* **algorithm,views:** Add heap operations ([aad5597](https://github.com/rainy-juzixiao/rainy-toolkit/commit/aad55979dd3e29791141d85b33648b78a6b1e989))
* **algorithm,views:** Add minimum/maximum and permutation operations ([b9b837b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b9b837b8700795ead763319ddd0fa5090b8a02cc))
* **algorithm,views:** Add modifying sequence operations ([76a5ab9](https://github.com/rainy-juzixiao/rainy-toolkit/commit/76a5ab9c3748fc876526c15dc89600478161a6af))
* **algorithm,views:** Add non-modifying sequence operations ([4631228](https://github.com/rainy-juzixiao/rainy-toolkit/commit/463122885a1662203b1968a81c038a6fc7ba2fc8))
* **algorithm,views:** Add partitioning operations ([c4467b4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c4467b47728ba73e1ec33aa5d38daad64a518b6f))
* **algorithm,views:** Add set operations ([f95fa7b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f95fa7b48a632115256644a9fcb55195a1d52326))
* **algorithm,views:** Add sorting operations ([45d5235](https://github.com/rainy-juzixiao/rainy-toolkit/commit/45d5235f5a8c25f34dfc2c1152570c127690ba20))
* **annotations:** add aspect and dont annotations ([6428080](https://github.com/rainy-juzixiao/rainy-toolkit/commit/642808062ecd1171a04ccf937b5faf13ca560daa))
* **arm64:** add macOS and Windows support for arm64_hwcap ([0e0a225](https://github.com/rainy-juzixiao/rainy-toolkit/commit/0e0a225f6a8e3ebad26c38ad6d2fc2ea097816bf))
* **ast:** add foundation AST module ([979261d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/979261db7d1688bfc604f6b65778a23ec2b66e29))
* centralize SIMD ISA configuration with RAINY_SIMD_ISA option ([36aff1b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/36aff1bcb491439b3b8ee1af83a5d9048a6ba83f))
* **collections,algorithm:** Add lazy replace views and eager replace algorithms ([29a3df5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/29a3df5339da97e3c1292dfe9a38073c0aaaa024))
* **collections:** add concurrent bidirectional list ([45dac4c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/45dac4c1b90703179288f44d391985882a554586))
* **collections:** add concurrent forward_list ([8b25d22](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8b25d22a3777519b6565b4ef95f3712e41f55501))
* **collections:** add concurrent map and atomic grow array ([fea82f2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/fea82f215ccc9535747153ca9d40d113b669d58c))
* **collections:** add concurrent unordered map and multimap ([c9d523f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c9d523fbba02359695625868b75cb69495b4123d))
* **collections:** add inplace_vector ([d0059a2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d0059a20f449066e9363387e3ff92a3e1f6e35ec))
* **collections:** add map, dense maps/sets and ring buffer ([fdb7fe4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/fdb7fe465b6770aa97facd325da3a9cc671a32a1))
* **collections:** expand concurrent map and grow array interfaces ([8385dec](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8385dec4757431c86bf0954c23762d18de35aef1))
* **collections:** merge concurrent unordered maps by node ([01442de](https://github.com/rainy-juzixiao/rainy-toolkit/commit/01442de1c7974e2674c6203c6dad2e1068845f53))
* **concurrency:** add RCU primitives and unit tests ([0d27cd0](https://github.com/rainy-juzixiao/rainy-toolkit/commit/0d27cd01dd6df4dbd0828ea88e23f8f1e5f59d79))
* **container:** add atom, cell, not_null, singleton and slot ([d328344](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d32834481a0450743faf877d88081d886ee87856))
* **core,os:** Add system info PAL, CPUID/arm64 detection and process management ([916d19e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/916d19e067c889ef8eb42672b2e46dd879224ae2))
* **core:** add atomic test suite and fix volatile/generic atomic support ([4380322](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4380322d00b528b865787d693ae39b440ee8e900))
* **core:** add bitset&lt;N&gt; container and test case. ([e5a1769](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e5a1769a5dbaee3905d92bbb284debc5f9e06c2d))
* **core:** add constexpr typeinfo system with inheritance registry ([7547b4a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/7547b4a8900668a507d09e6163a33dbf3d43c6f8))
* **core:** add move_iterator adaptor ([f1a63dc](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f1a63dc4a7eb6d792a84250b10e8ae6e7c4cbcff))
* **core:** add platform abstraction layer for threading primitives ([91783e1](https://github.com/rainy-juzixiao/rainy-toolkit/commit/91783e1003ae426a339891268a3b086ec62404b9))
* **core:** add rainy::text namespace aliases and implement print module ([7b47ef8](https://github.com/rainy-juzixiao/rainy-toolkit/commit/7b47ef8fa13539f5bc42fc7e804db266085bbbc5))
* **core:** add system_error factory functions and fix Windows mutex implementation ([e00053d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e00053d58b7fa2399d4229fd221f83a4d3db9e78))
* **core:** Added functional library for core. ([5fb0fd5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5fb0fd5d2d36f69abffbd912edf2f14dcc7b40c3))
* **core:** Added new exception class nullpointer_exception and throw func. ([a09a4c2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a09a4c27c52c02e310a6ec072f7f4c6db97a85dd))
* **core:** Added new feature enumeration and moon annotations and added test case ([3683e08](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3683e08ab4ede55374863e2fafea5345a63f8260))
* **core:** support long double in from_chars/to_chars ([d2027e3](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d2027e3c1119e469131cae6dd6848e73664bab91))
* **docs:** redesign vitepress theme and generate api docs from headers ([dbadd2f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/dbadd2fc65c41c709fa9998f4e4423ad2621137f))
* Enable condition_variable stop function and replace std::stop_token to concurreny::stop_token ([d9bc002](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d9bc0029f51bf87b315827572f0f203c5fdb0313))
* **exceptions:** add comprehensive exception handling framework ([339f783](https://github.com/rainy-juzixiao/rainy-toolkit/commit/339f7831a9e6c5a76f8a87c8ff524ce4292b31a6))
* **factory:** add object-pool, polymorphic and auto-registering factories ([600a2d3](https://github.com/rainy-juzixiao/rainy-toolkit/commit/600a2d385b59ea547dedbf354ed7b85f59dcb20e))
* fix compile error. ([16e4126](https://github.com/rainy-juzixiao/rainy-toolkit/commit/16e4126abc4b6b4fda719bb6941b833a69954cd8))
* **foundation:** add collections module and remove std::string dependency in os ([8f239ef](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8f239efc62b327914e24ad62fca72ce4a32d1468))
* **foundation:** add collections module with list and unordered_map ([9f6226b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/9f6226b84aaf30314e085c2ef9a0882ef96dedc3))
* **foundation:** Add concurrency, factory, os and poly targets ([1125377](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1125377957fe6f36db7d19cbc67498899c065032))
* **io:** Added full implement for io. ([ce21bc7](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ce21bc730c35022d9c058f15705fe3899ad2d38f))
* make foundation collections allocator-aware ([e409695](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e40969567f34cca6a4c962b5ee8e863d7d37386a))
* **mechanism:** add pattern matching ([cf0586e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cf0586e5ae6352143777e11beec54a174c81a955))
* **muziyan:** Update muziyan. ([ca20b2e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ca20b2e6dd2b24a716edbd72480f27e13c66907a))
* **platform:** implement new platform layers. ([5f703a7](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5f703a7b834d3e408ffdbd7c81d639647fbcde5e))
* **protobuf:** add direct struct codec and public protobuf facade ([601fecb](https://github.com/rainy-juzixiao/rainy-toolkit/commit/601fecb76d0159a41807715f30fbb9bb0d5bdc05))
* **protobuf:** add protobuf wire codec, config, parser and serializer ([1e43883](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1e4388390916eed11a06b97817ed56c7236cb61e))
* **sleepy:** html backend via tera + templates + integration ([483d58f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/483d58f71fd0985301722d81bd7777e6cbaa650b))
* **sleepy:** localise headings and fix reference page links ([8a297b8](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8a297b816a1814dfbbf932d1bbe7c102d287a0e0))
* **sleepy:** report undocumented entities and add [@show](https://github.com/show) ([bf52e44](https://github.com/rainy-juzixiao/rainy-toolkit/commit/bf52e445b264eb90f8fac9ffde9b14e1bfbfbdd3))
* **sleepy:** resolve using-declared members and add batch definition groups ([58a2a64](https://github.com/rainy-juzixiao/rainy-toolkit/commit/58a2a64cdfd0091390baf3d38e3ca3cc96f0c36b))
* **text:** add the foundation text module with lexical_cast ([61a9507](https://github.com/rainy-juzixiao/rainy-toolkit/commit/61a9507ac511b8da5277dd78f03b9d3844059ca0))
* **text:** re-export the public text interface through rainy::text ([fd18b7e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/fd18b7ece6196cb78feb9e88c141a0533443d9ff))
* **utility:** add arg_extractor and time ([a5e0009](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a5e000933a3f91c2ca4be0176e07b819f3fadba4))
* **willow:** complete the jsonnet backend ([78cd0fa](https://github.com/rainy-juzixiao/rainy-toolkit/commit/78cd0fa96554fb1863b4c12a2c89ccab0a9fc4dc))
* **willow:** implement HJSON configuration backend ([92cecf6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/92cecf65e3574f8c4b8b9645b4aba38f82afd89e))
* **willow:** implement INI configuration backend ([4ab0a03](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4ab0a0316bc54d3e82e449a187608e4dd4f73ca2))
* **willow:** implement MessagePack backend ([5471d20](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5471d206dbf44b7562a6113a43062ae892137d45))
* **willow:** implement the TOML, XML, BSON and CBOR backends ([6f6906e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/6f6906e5f866204382d72e90b48aee072337e217))


### Bug Fixes

* **annotations:** correct exception handling and template consistency in lifetime annotations ([e58cc9f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e58cc9f19d43038f365aac038d3096f506e982bb))
* **apple:** Try to fix apple mutex. ([804b5bc](https://github.com/rainy-juzixiao/rainy-toolkit/commit/804b5bc06a5d755148f5dc1e039af442ca338e27))
* **build:** detect the MSVC x86 and arm64 targets and scope MinGW linker flags ([c03c44d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c03c44d913c91f7191dafc0ea04ad54dce295e83))
* charconv exact decimal parsing and broader round-trip tests ([1f2c98c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1f2c98cdbce5eadf6236ae693eaa67128085e0cb))
* **ci:** restore release-please version tracking ([#82](https://github.com/rainy-juzixiao/rainy-toolkit/issues/82)) ([111fa8d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/111fa8d7ddc2ecc21bd6cdfed95292a28962c4e6))
* **ci:** track workspace Cargo lockfile for deploy build ([5181a7f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5181a7f5471b31b2af9b673378d4a070fe0e7794))
* **cmake:** Fix option ([b45205b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b45205b675e01e9cd2c379a06ec9007a3e3319f0))
* **cmake:** guard Catch2 test setup behind RAINY_ENABLE_TESTING ([6b1e2da](https://github.com/rainy-juzixiao/rainy-toolkit/commit/6b1e2da35411296a182d17b7b46e5f3925fe80af))
* **collections:** address Codex review findings in inline containers ([3335565](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3335565f164f4bbd3fdaa4c1e375e69001dc9097))
* **collections:** destroy non-trivial inplace_vector elements, construct before grow and preserve forward_list construction order ([a2f727a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a2f727a75a4c52153db6d927a39197147c576a4f))
* **collections:** Fix never-compiled views headers ([298a15a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/298a15ac15c472337bb84ac76cdc5df0bafdfb3e))
* **collections:** propagate allocators and repair list and hash table operations ([f92dbc9](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f92dbc9c56a2401c17b6cc57552dea63da480d38))
* **collections:** publish grow array values after initialization ([260813a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/260813a4c28ad406054f713445393d3553c066a3))
* **collections:** Stop transform_view from moving out of lvalue ranges ([acfda22](https://github.com/rainy-juzixiao/rainy-toolkit/commit/acfda22be3170f6182f4fe94937979225e216504))
* **collections:** store dense map values as their public type and recompute erase successors ([c57aa3e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c57aa3ed43ca4e287edca8738cf8e2de0ade2743))
* **collections:** use fully qualified core::memory::allocator_traits ([ee2ac1b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ee2ac1b2a0606fcd0538bba8cbfd0e0ad77628e1))
* **concurrency:** fix ([58155bf](https://github.com/rainy-juzixiao/rainy-toolkit/commit/58155bf7c5c20c98b1fde33c4217ffaac0528132))
* constrain to_address and use rainy is_const_v in map iterators ([4a8c279](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4a8c2791866f78dbea4b6f75dd7e99dc52ed03d2))
* **container:** correct any compound assignment and empty-state defects ([d0be66d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d0be66d8daf8a3c664dc09f2b6028fa9744ac5f0))
* **container:** Fix indirect and movable_box found by new tests ([5719049](https://github.com/rainy-juzixiao/rainy-toolkit/commit/571904941682c77982c8144a113fb7ea30836aba))
* core format, typeinfo and type traits fixes ([e92836e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e92836ed5af86166282b5a9f5e02bfb47d0a76b2))
* **core:** allocate the terminator in the zero count string constructor ([34fcb2f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/34fcb2fb519a15fcab228589eccf194a1b975c36))
* **core:** correct astral code point handling for 32-bit wide char types ([6a5f4dd](https://github.com/rainy-juzixiao/rainy-toolkit/commit/6a5f4dd00f753a6693ef65d21a856ad9f5607b20))
* **core:** correct astral code point handling for 32-bit wide char types ([2b4f2ed](https://github.com/rainy-juzixiao/rainy-toolkit/commit/2b4f2ed4b9d96c03aec94510ae456731e8bd0fb0))
* **core:** correct simd chunking, iterator adaptors and bit rotation ([76087ff](https://github.com/rainy-juzixiao/rainy-toolkit/commit/76087ff556c41983b090cc6a42e91c7feb17a733))
* **core:** derive the character and long numeric_limits from the platform ([45104da](https://github.com/rainy-juzixiao/rainy-toolkit/commit/45104daff829a899864fa26028dda1490f94f7ad))
* **core:** fix compile error. ([1180e95](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1180e957ca17265dc9d8e0865c06bc73a53cef29))
* **core:** Fix functor.cc ([a5a74ab](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a5a74abed2821eb9dddb4e1157465f5e4bd5b934))
* **core:** Fix functor.cc ([975f949](https://github.com/rainy-juzixiao/rainy-toolkit/commit/975f94977b974313b6d61f07bd0698ae47e765c9))
* **core:** Fix issues when using msvc compiler ([a8f7aaf](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a8f7aafa2c13eaa70298747a914fe3db06f0dc4f))
* **core:** Fix issues when using msvc compiler ([03d751f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/03d751f87b7d06aaecd59bc857f963b5729480e3))
* **core:** Fix kqueue.cxx and array.hpp also fix thread link error. ([a516d35](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a516d350a803ec4d2e25cccbebf71f97fb0ead02))
* **core:** format extended long double as hexadecimal and round general precision first ([ed82b82](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ed82b82119dd4c416065ddb04db2fc6d048176fe))
* **core:** honor the precision in the long double to_chars overload ([d3dab4d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d3dab4d796a41a3ef8767d7ece1599936cf3b7c9))
* **core:** index the de Bruijn table with 32-bit arithmetic ([1b558d6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1b558d63f4fc01d01331f74d7186e542a10ce200))
* **core:** leave the output value untouched when from_chars overflows ([5469324](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5469324a4e435879d459c7e8b0739f90a77f7ecd))
* **core:** repair stacktrace namespace, header guards, and add missing includes ([9800077](https://github.com/rainy-juzixiao/rainy-toolkit/commit/9800077908d1750963a0db2f026192a9eebd3cfa))
* **core:** replace std::decay_t with type_traits::other_trans::decay_t across codebase ([c1685c6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c1685c6e9cea348c11efb6f85de92b60e32ac149))
* **core:** use RAINY_USING_MSVC in the trailing zero count ([4a76e21](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4a76e21e4bbeae2c933464b46d948bee847bfb5a))
* **core:** use the AVX compare predicates in the MSVC simd backend ([cc3206a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cc3206a5368442c500b546ad8725978a4d2f0f66))
* exact decimal from_chars parsing with big-integer fallback ([e6dd7cb](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e6dd7cb2356e35bc603cdd55f10d2ba06ca0a2ec))
* **factory:** drop noexcept from lookups that can throw ([8db2209](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8db2209c38bf9b182defb1563fcf506b9e0a22ad))
* Fix atomic_double_word_support.cxx and atomic_explicit.cxx also fix module_context.cxx and process.cc ([352509a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/352509af4b7d36e864c0a9e3697ec03391e8aae6))
* fix atomic_double_word.cc ([a723ce0](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a723ce0474058b9e73547672d652c06e41920067))
* Fix atomic_explicit.cxx and macos_socket.cxx ([e77f872](https://github.com/rainy-juzixiao/rainy-toolkit/commit/e77f872303c9a7b4a81e67f32690c9b412acbaa8))
* Fix C++17 compatibility. ([3e31229](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3e31229e980faf49d978e987390ddcf732d02eaa))
* fix catch 2 not found ([ad5c8d7](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ad5c8d7a25157018859bbd03bb08f0a43b57e733))
* fix char_conv.cc, lexical_cast.cc, ssl_stream.cc ([cbdc285](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cbdc285df603d2e01c6f13432cb43b15ee77af03))
* fix cmake ([d286d87](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d286d878d84dc458d11b0a20d56c712d3f9699b4))
* fix cmake ([59003c9](https://github.com/rainy-juzixiao/rainy-toolkit/commit/59003c9d681a9d80486c757322a3756304345ab5))
* Fix compile error. ([144c959](https://github.com/rainy-juzixiao/rainy-toolkit/commit/144c9593ffdf7636818ab22bc5af3f323669900c))
* fix compile issues in hazard_pointer.cc ([24648fd](https://github.com/rainy-juzixiao/rainy-toolkit/commit/24648fd86dfa3771590ee1a544f7b2cd3c82f4c0))
* Fix exception throw function throw_runtime_error not found ([b2fcfc7](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b2fcfc7189bd145e90459d92fca3a996d28672b1))
* fix file_kqueue.cxx with macOS. ([a01a911](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a01a911883108497b79ab4b7f968c62a6538befb))
* fix filesystem.cc and message_queue.cc in macOS ([18acfa3](https://github.com/rainy-juzixiao/rainy-toolkit/commit/18acfa38106fbe0e59f4577b6bf50d4003d3a24a))
* Fix kqueue_descriptor.cxx and sysv_mq_descriptor.cxx ([367bf93](https://github.com/rainy-juzixiao/rainy-toolkit/commit/367bf93b39a03ede4bf21f885e6266658fb89fba))
* fix kqueue_descriptor.cxx and sysv_mq_descriptor.cxx compile error about priority and pair. ([015d953](https://github.com/rainy-juzixiao/rainy-toolkit/commit/015d95313c3a54652346d983562c10ab26d60001))
* fix link error in exception helper ([128d48c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/128d48ce81eabb817a40d85b3b1bc80885fa11d6))
* Fix marco in wstring_convert.hpp ([71fd80e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/71fd80e5fe90d5c59336685ce1916c37020fc5ee))
* Fix module_context.cxx and process.cxx. ([4cc8f5c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4cc8f5ce1fb3ce5534091beedfd9254201d9a96f))
* fix path.hpp. ([3999c3d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3999c3dc6d856371dbaa732c7476cc651647e42c))
* fix posix_semaphore_descriptor.cxx compile error in macOS. ([d09af84](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d09af8436c9004d1685b32e622f664fef5bed60d))
* fix process.cxx ([6e5b44b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/6e5b44b8c3c021d5894be2bbedd4087b1a65223c))
* fix random_access_file.cc and streamfile.cc std::ifstream error. ([5af55bd](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5af55bdec92e5017f73b668d0c358819968cfc7f))
* fix random_access_file.cc and streamfile.cc std::ofstream error. ([5f25ec6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5f25ec693bfc69abcec17080e2fc87a8688d67ef))
* fix random_access_file.cc and streamfile.cc. ([4dc28ae](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4dc28aef7a3aeb11c60ce934928fb69412ac6859))
* fix some compile error. ([1ea3f40](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1ea3f40ad37a0707e44009dd795531a2312ef30b))
* fix some issues in windows platform. ([4f840c5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4f840c5fd5f34aa83197bf82b3daf1db6cc14aca))
* Fix some issues when using module_context in windows. ([c4a4142](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c4a4142326ae0c4265d4f9ba510bbb0546bc0be2))
* Fix some issues with container. ([d688d06](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d688d0669695b43cf3d5df2f11fa2aeba5be1932))
* fix some issues. ([71dce34](https://github.com/rainy-juzixiao/rainy-toolkit/commit/71dce340c1ccd5d88109bbdc9e1c64ee292c4f2e))
* fix some macOS issues. ([a116c86](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a116c86c6ae1a6a493575ddb5c8d535c28fae133))
* Fix tss_ptr.cc compile error. ([bde733a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/bde733a9512895b13c7e5e391e6fe22ff91d9d69))
* fix tuple_like.cc ([bf038b3](https://github.com/rainy-juzixiao/rainy-toolkit/commit/bf038b36d3f48e0c1e210a9e90d82617447f4d6a))
* Fix wstring_convert.hpp ([10adb44](https://github.com/rainy-juzixiao/rainy-toolkit/commit/10adb443e3b739c9ac8021f4749661c767052291))
* **foundation:** Fix process.cxx ([618b550](https://github.com/rainy-juzixiao/rainy-toolkit/commit/618b55011b43dd2572be378b37d8012f2d0c8a7f))
* **foundation:** Fix thread.hpp and rcu ([d928dd1](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d928dd129aee147d4b24ee798a95f7f7be1ad246))
* **io, collections:** wrap Windows async socket ops in iocp_op and correct path/container defects ([47551bf](https://github.com/rainy-juzixiao/rainy-toolkit/commit/47551bfac7b79bcc71052bd00a7f8897959440e9))
* **io,cmake:** balance async_connect work count and restore target export ([b14d825](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b14d825e21b5cb439a50967b5e9dcb911b5cd7a9))
* **io:** fix ([6a03fe0](https://github.com/rainy-juzixiao/rainy-toolkit/commit/6a03fe034d98ad346f28f0e18d7023c867a35705))
* **io:** fix ([9f86c3a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/9f86c3ac4e8250332fedf537033c5bead2134d29))
* **io:** fix ([5859fd2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5859fd29a7acdae24f3951c7497c766862120a67))
* **io:** fix address.hpp ([279e8f2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/279e8f24d99f751d389513abd378eacd73ce15a3))
* **io:** fix endpoint.hpp ([052ab48](https://github.com/rainy-juzixiao/rainy-toolkit/commit/052ab4832378acf9e7c2cca88245bab2fa64e935))
* **io:** fix kqueue ([cdf1ee5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cdf1ee5b3cfc3822dca675bb00a360739d6333f9))
* **io:** fix namespace not found in kqueue.cxx ([d4968f8](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d4968f8b031d552652e3b633c6ec05713aee1b20))
* **io:** fix network.hpp ([25c623e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/25c623e6ae33f30c26b131319c29f35451c21682))
* **io:** fix path.hpp ([075bc3c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/075bc3cbda1d1958809fe20b5b786027d4f6f497))
* **io:** fix ssl error in network ([93fba44](https://github.com/rainy-juzixiao/rainy-toolkit/commit/93fba448c83d482a3ce636b534223c122a01bc18))
* **io:** fix timer ([0ccbbb4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/0ccbbb4e20817c46279874a51606f6a7d2de9b18))
* **io:** guard io_uring submit with mutex, align iocp scope ordering and add nested-run test ([d58a614](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d58a614e448e5e0c3ff760afb76db868822e1149))
* **io:** report async datagram/accept results instead of reissuing the syscall ([1229971](https://github.com/rainy-juzixiao/rainy-toolkit/commit/122997172538b10c20566c8762ea637f1c00e66a))
* **io:** set connect to nonblocking and preserve connect errors on macOS ([ea94bb4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ea94bb42a39b8f519abec696b9af471b3ac3a441))
* **io:** use fully qualified core::memory::allocator_traits ([69e5591](https://github.com/rainy-juzixiao/rainy-toolkit/commit/69e55917427bafff70dc085a3ce3c73931f3082b))
* **io:** use fully qualified core::memory::allocator_traits ([1f98e97](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1f98e972fbbfcd3dadad071cdffa4ea4c724718d))
* **io:** wake the target context when posting across contexts ([cac1991](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cac199120eeb1846a689334c139f68eb5f813cac))
* keep thread local memory pool alive for the whole thread lifetime ([db9248a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/db9248ac342405e03aff26b1ffb595c46f6eb79e))
* make vector move assignment allocator-aware ([c49d8cb](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c49d8cb3708f4b7cc73bb7a29466d28181be915b))
* mark exception throw helpers as noreturn ([a605197](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a605197d9740382f37074fd2bef3bb54e604f0f5))
* **memory:** keep hazard registry alive through domain teardown ([4097132](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4097132f199bc9e18b3d00cd7e439ddf96b3f34e))
* **network:** Added dependency for test case ([23fcc49](https://github.com/rainy-juzixiao/rainy-toolkit/commit/23fcc49bf0b587c112dad5b1f93cf63d4620d7c9))
* **network:** Added OpenSSL::Crypto dependency ([a1bd927](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a1bd927f480d18977efb32b8960ff05056e1ab65))
* **os:** Fix process function link error. ([647c10e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/647c10e15be1e321a49becf62e05d6302e34b9de))
* remove std filesystem. ([d7ce551](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d7ce551c674c5d0a8e8fe017e83efe50146effb5))
* remove std::numeric_limits call ([dda9934](https://github.com/rainy-juzixiao/rainy-toolkit/commit/dda9934a0636060c95dc030d6251b06d33d1ee82))
* repair bucket local iterators and allocator-aware move assignment ([06e4d95](https://github.com/rainy-juzixiao/rainy-toolkit/commit/06e4d9550667f008ba349b065833ed56df1555ef))
* repair the simd, container and windows build regressions ([689195c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/689195c3289f9452226ebf8cdd21a2171e0bc186))
* replace the direct_message concepts and correct the SIMD ISA option ([7d1cbe4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/7d1cbe406f849b9e88b7a7b78656b858d1298814))
* **simd:** avoid function-pointer NTTP in basic_mask comparisons ([04c5330](https://github.com/rainy-juzixiao/rainy-toolkit/commit/04c53309a685092c2b5187d361049c6cfb0755f1))
* **simd:** derive basic_mask operator!= from operator== ([07d1f20](https://github.com/rainy-juzixiao/rainy-toolkit/commit/07d1f20e5f44a4cb6efaf4735578d6990611520d))
* **simd:** fix has_single_bit ([093628d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/093628d737ca3ae0a60e42394985b5381e5245c0))
* **simd:** fix inconsistent with constexpr ([34183d2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/34183d21b9ea37f232dcdaa46f2f5d273bdc707e))
* **simd:** use vmvnq for arm64 bitwise negation ([ede6a33](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ede6a3361668b74e55a5a7cdcbf88cf847188be2))
* **sleepy:** repair html backend, drop dead code, add progress bar ([ae778a8](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ae778a8168b4d5fbcfbb42d2a03fd265f802f7cf))
* **sleepy:** validate output names and escape script payloads ([4110c88](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4110c883887f6c614598c786cb9177bd56a31dfe))
* **tektite:** remove ([0d28f78](https://github.com/rainy-juzixiao/rainy-toolkit/commit/0d28f78b630849a73efef673049d0d943eb1662f))
* temp disable stop token. ([8369728](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8369728613f075ca27412a5026f8d948a0de1c26))
* **test:** Fix format test case in cxx26 ([1a840cc](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1a840ccef5b23ae15df9bb6721155a31fcaba6d8))
* **test:** Fix functor test case. ([19871ec](https://github.com/rainy-juzixiao/rainy-toolkit/commit/19871eca8efd7492feff0e2e43444d00ecbe89b4))
* **test:** Fix tuple test case in cxx26 ([dbd03a9](https://github.com/rainy-juzixiao/rainy-toolkit/commit/dbd03a9ad57e155eb0b490baf0c28c00f6e4ed11))
* **text:** append UTF-16 code units one at a time in append_one ([fd59e22](https://github.com/rainy-juzixiao/rainy-toolkit/commit/fd59e22340b59c366dab01776e0762360baade43))
* **text:** validate encodings and float narrowing in lexical_cast ([f0b34f6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f0b34f6d15ef116a7a90448db38fdb9c31957d98))
* **type_traits:** Fix bugs found by new type_traits tests ([a606935](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a6069351b90b015199f07980bf44204bab66be09))
* **utility:** Add missing includes for bit and reverse_iterator ([493a8ad](https://github.com/rainy-juzixiao/rainy-toolkit/commit/493a8ad2be716348fe9e7afb6f7f1081bead601b))
* **willow:** bound jsonnet parsing and correct evaluation semantics ([c09bfa9](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c09bfa947de7df606915a342b363f39d380c3c60))
* **willow:** bound parser nesting and validate binary container lengths ([f602dae](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f602daee6da7f8153d2ad7e82aad905f903d64e9))
* **willow:** bound the binary backends and validate direct codec lengths ([6f84a56](https://github.com/rainy-juzixiao/rainy-toolkit/commit/6f84a561af90cf21eee45ac295790638ab236f7c))
* **willow:** escape non-ASCII characters in the json family serializers ([3f657e4](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3f657e4dcc22eb92600b8d669b8a87ef460ff278))
* **willow:** fix unresolved symbol in windows msvc. ([4ac7b45](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4ac7b45860d851edfbe867925e56dc1ae5cc5f06))
* **willow:** guard document indexing and bind values to their memory resource ([dbe476f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/dbe476f0d8cbc661a5537cf2f356ad9ced0af10a))
* **willow:** guard native calls and compare jsonnet values deeply ([2e74f26](https://github.com/rainy-juzixiao/rainy-toolkit/commit/2e74f269cd0eae07920c138e97f7a7b7499a7d32))
* **willow:** harden the toml, yaml and xml backends ([63a481e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/63a481eeabd8a3c218f3c6cebc651c66a74a71ba))
* **willow:** index and slice jsonnet strings by code point ([2ba7a56](https://github.com/rainy-juzixiao/rainy-toolkit/commit/2ba7a56c982684deb38a7f58f1d11ca749bb845b))
* **willow:** replace constant division by zero in hjson dump test ([cb4c7f1](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cb4c7f127cf9ecb43ff59aa992dab88d42b540e1))
* **willow:** validate jsonnet slice bounds, arity and character arguments ([2f3ff4d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/2f3ff4de4ab5563c423e83ba123a44a1833b18c9))
* **workflow:** Fix cleanup.yaml ([39a37c6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/39a37c65c318c73445594106381034a7b4e22a31))


### Performance Improvements

* avoid redundant copies in yaml string serialization ([8da5d9b](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8da5d9b963ef3e78da49ed2d4f4ddc1334452f9a))
* route vector construction paths through uninitialized helpers ([3b99f79](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3b99f79b60d5de22a398331a91d54fc932f8f86d))


### Code Refactoring

* **exceptions:** improve exception implementation and fix semantic issues ([984847d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/984847db378f01871561e593cca06c2753702299))

## [1.2.0](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v1.1.1...v1.2.0) (2026-07-30)


### Features

* **algorithm:** Added new algorithm and test case. ([cc78208](https://github.com/rainy-juzixiao/rainy-toolkit/commit/cc78208b7fc3f4fe90d2f535db23cdc626cdc714))
* **chore:** Added diagnostics library. ([b9e0742](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b9e07427869ab6a71da7ea127b6a635941e53704))
* **container:** Enhance tuple and variant with allocator support ([c3a7fbe](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c3a7fbeb63a115a3d4a431ca23ed39e52e4d435c))
* **core:** Add memory library ([615fae2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/615fae208e8d1e096f5c69555fd182887af3f209))
* **core:** Add type_traits library. ([838093a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/838093af75c6588911b065f89b3221140a9e70f2))
* **core:** add utility core library. ([18ecb85](https://github.com/rainy-juzixiao/rainy-toolkit/commit/18ecb85ea9b64dde85a21040987262bbc78c0ddb))
* **core:** Added atomic operations and filesystem operations, also fix some compile errors with use crosscompile from linux to windows. ([9734a80](https://github.com/rainy-juzixiao/rainy-toolkit/commit/9734a8025e8ddfe4bedad87b6d1e27276f689c0d))
* **core:** Added collections library. ([bee8178](https://github.com/rainy-juzixiao/rainy-toolkit/commit/bee8178a99c42fac4fbac6de771e865d2d3fe341))
* **core:** Added container library. ([78ee73e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/78ee73e837d7de3d9922e03def31593458b669fe))
* **core:** Added temporary_buffer for memory. ([af636ff](https://github.com/rainy-juzixiao/rainy-toolkit/commit/af636fff1b2a2a17b361032d504278625be70c27))
* **core:** Added text library. ([fbf4333](https://github.com/rainy-juzixiao/rainy-toolkit/commit/fbf43338487c877b31b6022ee265a68c2eebbb63))
* **core:** Fix some issues and remove add_rainy_library and add_rainy_interface_library, replaced by rainy_configure_target ([5850fa2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5850fa2e8f5dc14495aaaf84cd15a83e9dd84ffb))
* **memory:** add destroy and construct method for allocator. ([de3b73d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/de3b73dbacf6b448527e61c7c68efdc9c9d6fc73))
* **memory:** add max_size method. ([4668d2e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4668d2e1869d7c49816a15f05bab1dbb883e883f))
* **platform:** add ctz function. ([917b5ac](https://github.com/rainy-juzixiao/rainy-toolkit/commit/917b5ac2a29b4ed44e3cb6e6cd7b23a09ecf12bb))
* **poly:** Add poly library with basic_poly, CMake config, and unit tests ([7736cc7](https://github.com/rainy-juzixiao/rainy-toolkit/commit/7736cc777925278c6e92bbaa99d98bfc6b625f3f))
* **sleepy:** add __MUZIYAN_IS_HERE__ macro and ignored_namespaces config ([3c38125](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3c38125c1ebc012ce50334ba2dcf0a3dedb09b16))
* **sleepy:** add --root arg and improve diagnostic output ([a58f582](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a58f582212296b0de0a9aebd4fcd812d847f02b8))
* **sleepy:** add [@module](https://github.com/module) tag support and VitePress reference site generator ([a835ce0](https://github.com/rainy-juzixiao/rainy-toolkit/commit/a835ce048a9ad5c731f4e8621cce059598a27cc5))
* **sleepy:** add free function overload resolution ([da315b3](https://github.com/rainy-juzixiao/rainy-toolkit/commit/da315b325f8ab8b7895faddad1d880baa45b5658))
* **sleepy:** add variable template and constant support ([c829ec2](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c829ec2b760e29c58afb75b552aeb85afd0d9b4f))
* **sleepy:** split enums and enum classes in generated docs ([0ab64ff](https://github.com/rainy-juzixiao/rainy-toolkit/commit/0ab64fffb96ae93b630e671c85296272fadde06c))
* **utility:** Added more hash support. ([7f9fd78](https://github.com/rainy-juzixiao/rainy-toolkit/commit/7f9fd786bed735879e20dcd2d6f23013f3c78bc6))


### Bug Fixes

* **algorithm:** Fix compile issues. ([9edf725](https://github.com/rainy-juzixiao/rainy-toolkit/commit/9edf725836d905ed5343871c0eda31f629684490))
* **collections:** replace or to || ([5c25f5c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5c25f5c1187e50f25de9bc83e5113462337f51d0))
* **container:** Fix ambiguous in implements::get_val ([7c4fba5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/7c4fba5ceba02d344f5ef504e01d419de6b3173e))
* **container:** Fix compile issues. ([3bca42f](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3bca42f5a79b0821e3d3e0ba202e899936240f58))
* **core:** Added monostate for platform.hpp and refactor to fix test case error in temporary_buffer.cc. ([f39408e](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f39408eb323cbb38fde4e2f49d75e46dad5c93e4))
* **core:** fallback remove add_rainy_interface_library. ([c4fc933](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c4fc9332f79ad894eb3859003eb05daad2cd1328))
* **diagnostics:** Fix compile errors. ([2365780](https://github.com/rainy-juzixiao/rainy-toolkit/commit/236578025b28698309f9f6baebf2cd869b543202))
* **diagnostics:** Fix source location error. ([b9e4d98](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b9e4d983155504f9c6e5e0298414eaeaacb8d809))
* enforce ARM64 check. ([0a0ee90](https://github.com/rainy-juzixiao/rainy-toolkit/commit/0a0ee9088510dd72cdf5318c484dfd7fb5d322fd))
* **exceptions:** Fix link error. ([d41924d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d41924dcf844b4c6ac083dc5ec76da14b0e4bc86))
* fix properties.hpp ([b9c551c](https://github.com/rainy-juzixiao/rainy-toolkit/commit/b9c551ce8c3bf4412345d732e96364cfd929be1c))
* Fix rainy-toolkit-core-unit-test ([4c22243](https://github.com/rainy-juzixiao/rainy-toolkit/commit/4c2224303d5606237067a00a30c7f8912bddf4e5))
* Fix system_info.cxx ([4224009](https://github.com/rainy-juzixiao/rainy-toolkit/commit/422400977ac8959d6a41d41bc127c521a8425e26))
* **memory:** Ensure max_size is constexpr from cxx20. ([1063ff6](https://github.com/rainy-juzixiao/rainy-toolkit/commit/1063ff64c705051f9ff874bf415cb31e36a15de5))
* **memory:** fix some compile errors. ([3c35b2d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3c35b2dda2256fca0ac28774f0d7469f9596697f))
* **platform:** add rainy::utility::monostate type and fix implicit declaration in filesystem.cc on POSIX ([8651cbf](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8651cbf00c5229965cfb3e9628ce84e964709ba4))
* **platform:** Fix system_info.cxx compile issues in windows. ([add5932](https://github.com/rainy-juzixiao/rainy-toolkit/commit/add5932310a4b75246e87f5911dc9069d37550cf))
* **sleepy:** Fix escape for markdown generator. ([f7b1ac5](https://github.com/rainy-juzixiao/rainy-toolkit/commit/f7b1ac5871a5850fea681251ea652e37ac710188))
* **type_traits:** fix some compile issues. and remove some internal function. ([edda8bb](https://github.com/rainy-juzixiao/rainy-toolkit/commit/edda8bbb0efbd269a90f79cfb454839f2d3e1edf))
* **utility:** Fix compile issues. ([44dd101](https://github.com/rainy-juzixiao/rainy-toolkit/commit/44dd101b94d6793a9e04ee72381c8aa17d073f72))

## [1.1.1](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v1.1.0...v1.1.1) (2026-05-20)


### Bug Fixes

* Fix compile issues in C++23 for stacktrace.hpp ([41703bd](https://github.com/rainy-juzixiao/rainy-toolkit/commit/41703bd4279c1a040251503e13d93e9c68198620))

## [1.1.0](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v1.0.0...v1.1.0) (2026-05-19)


### Features

* Refactor core components and remove unused files and headers ([d83355d](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d83355df55d03085135e19750016b0a7b4020bac))

## [1.0.0](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.8.5...v1.0.0) (2026-05-16)


### ⚠ BREAKING CHANGES

* Added full io component.

### Features

* Added full io component. ([3663992](https://github.com/rainy-juzixiao/rainy-toolkit/commit/3663992f67cee1c75643c3d47002ed236c537dcf))

## [0.8.5](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.8.4...v0.8.5) (2026-05-05)


### Bug Fixes

* fix compiler issues in cpp23 and in macOS environment ([203d7a8](https://github.com/rainy-juzixiao/rainy-toolkit/commit/203d7a87ff9cc9915b5cb4cc8ee67bb556d8bbeb))

## [0.8.4](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.8.3...v0.8.4) (2026-05-04)


### Bug Fixes

* Added commit check in auto_tag.yml ([ceebb33](https://github.com/rainy-juzixiao/rainy-toolkit/commit/ceebb337e525a231a37317a616f2f96190b2db15))

## [0.8.3](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.8.2...v0.8.3) (2026-05-04)


### Bug Fixes

* to fix auto_tag.yml ([c8446b9](https://github.com/rainy-juzixiao/rainy-toolkit/commit/c8446b987a857d4ba30f2c281f9a1e88e45206e0))

## [0.8.2](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.8.1...v0.8.2) (2026-05-04)


### Bug Fixes

* to fix auto_tag.yml ([8801940](https://github.com/rainy-juzixiao/rainy-toolkit/commit/8801940281cd12cb1913a7c7e0b76716d49e6ff8))

## [0.8.1](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.8.0...v0.8.1) (2026-05-04)


### Bug Fixes

* to fix document report.md(patch 1) ([d2f4568](https://github.com/rainy-juzixiao/rainy-toolkit/commit/d2f4568a869244beaf2d270377478ce1f4d56e6b))

## [0.8.0](https://github.com/rainy-juzixiao/rainy-toolkit/compare/v0.7.4...v0.8.0) (2026-05-04)


### Features

* Added macOS support and added cxx26 reflection support ([5926a0a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5926a0a5e048f964b2c12fa32d66115240b84241))
* Merge pull request [#45](https://github.com/rainy-juzixiao/rainy-toolkit/issues/45) from rainy-juzixiao/revert-44-develop ([5926a0a](https://github.com/rainy-juzixiao/rainy-toolkit/commit/5926a0a5e048f964b2c12fa32d66115240b84241))
