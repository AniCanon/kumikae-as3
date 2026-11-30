package app.anicanon.kumikae.as3.language

/** Structural context only: names and types remain the compiler's responsibility. */
internal class As3LexicalContext {
    private val frames = ArrayDeque<Int>()
    var regexAllowed = true
        private set
    private var statement = true
    private var pending = NONE
    private var property = false
    private var asyncModifier = false

    // The editor keeps sixteen bits of a restartable lexer's state, sign-extended, so a packed state stays
    // below 0x8000. Class members' nesting fits; deeper input is REPLAY, which the editor never restarts
    // at and which start() lexes again from the top: never a truncated stack, and never an interning table
    // that grows with the document's edit history.
    val state: Int
        get() {
            if (frames.size > MAX_PACKED_DEPTH || asyncModifier || pending > 7) return REPLAY
            var stack = 1
            for (frame in frames) {
                if (frame > FRAME_KIND) return REPLAY
                stack = (stack shl 4) or frame
            }
            return (stack shl FLAG_BITS) or (pending shl 3) or
                (if (property) 4 else 0) or (if (statement) 2 else 0) or (if (regexAllowed) 1 else 0)
        }

    fun restore(state: Int) {
        frames.clear()
        asyncModifier = false
        regexAllowed = state == 0 || state and 1 != 0
        statement = state == 0 || state and 2 != 0
        property = state and 4 != 0
        pending = (state ushr 3) and 7
        var stack = state ushr FLAG_BITS
        while (stack > 1) {
            frames.addFirst(stack and 15)
            stack = stack ushr 4
        }
    }

    fun value() {
        asyncModifier = false
        regexAllowed = false
        statement = false
        property = false
    }

    fun word(word: String) {
        if (property) {
            value()
            return
        }
        when {
            word == "function" -> {
                pending = if (statement) FUNCTION_DECLARATION else FUNCTION_EXPRESSION
                if (asyncModifier) pending = pending or ASYNC
            }

            pending and RETURN_TYPE != 0 -> {
                pending = pending and RETURN_TYPE.inv()
                if (word == (if (pending and ASYNC != 0) "Stream" else "Sequence")) pending = pending or GENERATOR
            }

            word in CONTROL -> pending = CONTROL_PAREN

            word == "each" && pending == CONTROL_PAREN -> Unit

            word == "class" || word == "interface" || word == "package" -> pending = DECLARATION_BODY
        }
        asyncModifier = word == "async"
        regexAllowed = when (word) {
            "await" -> functionAllows(ASYNC)
            "yield" -> statement && functionAllows(GENERATOR)
            else -> word in PREFIXES
        }
        statement = word in STATEMENTS || (statement && word in MODIFIERS)
    }

    private fun functionAllows(flag: Int): Boolean {
        val function = frames.lastOrNull { it and FUNCTION_BODY != 0 } ?: return false
        return function and flag != 0
    }

    fun punctuation(char: Char) {
        asyncModifier = false
        if (pending and RETURN_TYPE != 0) pending = pending and RETURN_TYPE.inv()
        when (char) {
            '(' -> {
                frames.addLast(
                    when (pending and FRAME_KIND) {
                        CONTROL_PAREN, FUNCTION_DECLARATION, FUNCTION_EXPRESSION -> pending
                        else -> PAREN
                    },
                )
                pending = NONE
                statement = false
                regexAllowed = true
            }

            ')' -> {
                val frame = pop()
                pending = when (frame and FRAME_KIND) {
                    FUNCTION_DECLARATION -> DECLARATION_BODY or FUNCTION_BODY or (frame and ASYNC)
                    FUNCTION_EXPRESSION -> EXPRESSION_BODY or FUNCTION_BODY or (frame and ASYNC)
                    else -> NONE
                }
                statement = frame == CONTROL_PAREN
                regexAllowed = statement
            }

            '{' -> {
                val frame = when {
                    pending and FUNCTION_BODY != 0 -> pending
                    pending == DECLARATION_BODY || statement -> BLOCK
                    else -> OBJECT
                }
                frames.addLast(frame)
                pending = NONE
                statement = frame != OBJECT
                regexAllowed = true
            }

            '}' -> {
                statement = pop() and FRAME_KIND == BLOCK
                regexAllowed = statement
                pending = NONE
            }

            '?' -> {
                frames.addLast(CONDITIONAL)
                statement = false
                regexAllowed = true
            }

            ':' -> {
                if (pending and FUNCTION_BODY != 0) pending = pending or RETURN_TYPE
                statement = when (frames.lastOrNull()) {
                    CONDITIONAL -> {
                        pop()
                        false
                    }

                    OBJECT -> {
                        pending = NONE
                        false
                    }

                    else -> pending == NONE
                }
                regexAllowed = true
            }

            ';' -> {
                statement = true
                regexAllowed = true
                pending = NONE
            }

            else -> {
                regexAllowed = char !in "]."
                statement = false
            }
        }
        property = char == '.'
    }

    private fun pop() = if (frames.isEmpty()) NONE else frames.removeLast()

    companion object {
        const val REPLAY = -1
        private const val FLAG_BITS = 6
        private const val FRAME_KIND = 15

        // The function body controls whether a contextual word can introduce a regex operand.
        private const val FUNCTION_BODY = 16
        private const val ASYNC = 32
        private const val GENERATOR = 64
        private const val RETURN_TYPE = 128
        private const val MAX_PACKED_DEPTH = 2 // A sentinel bit and two four-bit frames, above the flags.
        private const val CONDITIONAL = 8
        private const val NONE = 0
        private const val BLOCK = 1
        private const val OBJECT = 2
        private const val PAREN = 3
        private const val CONTROL_PAREN = 4
        private const val FUNCTION_DECLARATION = 5
        private const val FUNCTION_EXPRESSION = 6
        private const val EXPRESSION_BODY = 7
        private const val DECLARATION_BODY = BLOCK
        private val CONTROL = setOf("if", "while", "for", "switch", "catch", "with")
        private val PREFIXES =
            setOf("else", "do", "return", "throw", "case", "delete", "typeof", "void", "new", "in", "is", "as")
        private val STATEMENTS = setOf("else", "do", "try", "finally")
        private val MODIFIERS = setOf(
            "public", "private", "protected", "internal", "static", "final", "override", "native", "dynamic", "async",
        )
    }
}
