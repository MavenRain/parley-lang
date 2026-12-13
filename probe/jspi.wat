(module
  (import "local" "wait" (func $wait (param i32) (result i32)))
  (func (export "entry") (param i32) (result i32)
    local.get 0
    call $wait
    i32.const 1
    i32.add))
