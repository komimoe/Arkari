#include "llvm/Transforms/Obfuscation/Utils.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/EHPersonalities.h"
#include "llvm/IR/NoFolder.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/IR/IntrinsicsAArch64.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/Support/MathExtras.h"
#include "llvm/TargetParser/Triple.h"

#include <random>
#include <algorithm>

namespace llvm {
// Shamefully borrowed from ../Scalar/RegToMem.cpp :(
bool valueEscapes(Instruction *Inst) {
  BasicBlock *BB = Inst->getParent();
  for (Value::use_iterator UI = Inst->use_begin(), E = Inst->use_end(); UI != E;
       ++UI) {
    Instruction *I = cast<Instruction>(*UI);
    if (I->getParent() != BB || isa<PHINode>(I)) {
      return true;
    }
  }
  return false;
}

void fixStack(Function *f) {
  // Try to remove phi node and demote reg to stack
  SmallVector<PHINode *, 16>     tmpPhi;
  SmallVector<Instruction *, 16> tmpReg;
  BasicBlock *                   bbEntry = &*f->begin();

  do {
    tmpPhi.clear();
    tmpReg.clear();

    for (Function::iterator i = f->begin(); i != f->end(); ++i) {

      for (BasicBlock::iterator j = i->begin(); j != i->end(); ++j) {

        if (isa<PHINode>(j)) {
          PHINode *phi = cast<PHINode>(j);
          tmpPhi.push_back(phi);
          continue;
        }
        if (!(isa<AllocaInst>(j) && j->getParent() == bbEntry) &&
            (valueEscapes(&*j) || j->isUsedOutsideOfBlock(&*i))) {
          tmpReg.push_back(&*j);
          continue;
        }
      }
    }
    for (unsigned int i = 0; i != tmpReg.size(); ++i) {
      DemoteRegToStack(*tmpReg[i]);
    }

    for (unsigned int i = 0; i != tmpPhi.size(); ++i) {
      DemotePHIToStack(tmpPhi[i]);
    }

  } while (tmpReg.size() != 0 || tmpPhi.size() != 0);
}

CallBase *fixEH(CallBase *CB) {
  const auto BB = CB->getParent();
  if (!BB) {
    return CB;
  }
  const auto Fn = BB->getParent();
  if (!Fn || !Fn->hasPersonalityFn()
      || !isScopedEHPersonality(
          classifyEHPersonality(Fn->getPersonalityFn()))) {
    return CB;
  }
  const auto BlockColors = colorEHFunclets(*Fn);
  const auto BBColor = BlockColors.find(BB);
  if (BBColor == BlockColors.end()) {
    return CB;
  }
  const auto &ColorVec = BBColor->getSecond();
  assert(ColorVec.size() == 1 && "non-unique color for block!");

  const auto EHBlock = ColorVec.front();
  if (!EHBlock || !EHBlock->isEHPad()) {
    return CB;
  }
  const auto EHPad = &*EHBlock->getFirstNonPHIIt();

  const OperandBundleDef OB("funclet", EHPad);
  auto *NewCall = CallBase::addOperandBundle(CB, LLVMContext::OB_funclet, OB,
                                             CB->getIterator());
  NewCall->copyMetadata(*CB);
  CB->replaceAllUsesWith(NewCall);
  CB->eraseFromParent();
  return NewCall;
}

void LowerConstantExpr(Function &F) {
  SmallPtrSet<Instruction *, 8> WorkList;

  for (inst_iterator It = inst_begin(F), E = inst_end(F); It != E; ++It) {
    Instruction *I = &*It;

    if (isa<LandingPadInst>(I) || isa<CatchPadInst>(I) || isa<
          CatchSwitchInst>(I) || isa<CatchReturnInst>(I))
      continue;
    if (auto *II = dyn_cast<IntrinsicInst>(I)) {
      if (II->getIntrinsicID() == Intrinsic::eh_typeid_for) {
        continue;
      }
    }

    for (unsigned int i = 0; i < I->getNumOperands(); ++i) {
      if (isa<ConstantExpr>(I->getOperand(i)))
        WorkList.insert(I);
    }
  }

  while (!WorkList.empty()) {
    auto         It = WorkList.begin();
    Instruction *I = *It;
    WorkList.erase(*It);

    if (PHINode *PHI = dyn_cast<PHINode>(I)) {
      for (unsigned int i = 0; i < PHI->getNumIncomingValues(); ++i) {
        Instruction *TI = PHI->getIncomingBlock(i)->getTerminator();
        if (ConstantExpr *CE = dyn_cast<
          ConstantExpr>(PHI->getIncomingValue(i))) {
          Instruction *NewInst = CE->getAsInstruction();
          NewInst->insertBefore(TI->getIterator());
          PHI->setIncomingValue(i, NewInst);
          WorkList.insert(NewInst);
        }
      }
    } else {
      for (unsigned int i = 0; i < I->getNumOperands(); ++i) {
        if (ConstantExpr *CE = dyn_cast<ConstantExpr>(I->getOperand(i))) {
          Instruction *NewInst = CE->getAsInstruction();
          NewInst->insertBefore(I->getIterator());
          I->replaceUsesOfWith(CE, NewInst);
          WorkList.insert(NewInst);
        }
      }
    }
  }
}

bool expandConstantExpr(Function &F) {
  bool                Changed = false;
  LLVMContext &       Ctx = F.getContext();
  IRBuilder<NoFolder> IRB(Ctx);

  for (auto &BB : F) {
    for (auto &I : BB) {
      if (I.isEHPad() || isa<AllocaInst>(&I) || isa<IntrinsicInst>(&I) ||
          isa<SwitchInst>(&I) || I.isAtomic()) {
        continue;
      }
      auto CI = dyn_cast<CallInst>(&I);
      auto GEP = dyn_cast<GetElementPtrInst>(&I);
      auto IsPhi = isa<PHINode>(&I);
      auto InsertPt = IsPhi
                        ? F.getEntryBlock().getFirstInsertionPt()
                        : I.getIterator();
      for (unsigned i = 0; i < I.getNumOperands(); ++i) {
        if (CI && CI->isBundleOperand(i)) {
          continue;
        }
        if (GEP && (i < 2 || GEP->getSourceElementType()->isStructTy())) {
          continue;
        }
        auto Opr = I.getOperand(i);
        if (auto CEP = dyn_cast<ConstantExpr>(Opr)) {
          IRB.SetInsertPoint(InsertPt);
          auto CEPInst = CEP->getAsInstruction();
          IRB.Insert(CEPInst);
          I.setOperand(i, CEPInst);
          Changed = true;
        }
      }
    }
  }
  return Changed;
}

IntegerType *getPageTableIntTy(Module &M) {
  return IntegerType::get(M.getContext(),
                          M.getDataLayout().getPointerSizeInBits());
}

ConstantInt *getPageTableConstant(IntegerType *Ty, uint64_t Value) {
  return ConstantInt::get(Ty, Value, /*IsSigned=*/false,
                          /*ImplicitTrunc=*/true);
}

void maskCipher(uint8_t  mask, APInt &preIndex, uint64_t objKey,
                unsigned newIndex) {
  switch (mask) {
  case 1:
    preIndex = -preIndex;
    break;
  case 2:
    preIndex = preIndex.rotl(static_cast<unsigned>(objKey + newIndex));
    break;
  case 3:
    preIndex = preIndex.byteSwap();
    break;
  case 4:
    preIndex = ~preIndex;
    break;
  case 5:
    preIndex = preIndex.rotr(static_cast<unsigned>(objKey - newIndex));
    break;
  case 6:
    preIndex += objKey;
    break;
  case 7:
    preIndex -= objKey;
    break;
  case 8: {
    unsigned Half = preIndex.getBitWidth() / 2;
    APInt    Mask = APInt::getLowBitsSet(preIndex.getBitWidth(), Half);
    APInt    Hi = preIndex.lshr(Half) & Mask;
    APInt    Lo = preIndex & Mask;
    preIndex = (Hi << Half) | (Hi ^ Lo);
    break;
  }
  case 9:
    preIndex ^= (objKey + newIndex);
    break;
  case 10:
    preIndex ^= ~objKey;
    break;
  case 11:
    preIndex ^= (objKey - newIndex);
    break;
  case 12:
    preIndex ^= (objKey * newIndex);
    break;
  case 13:
    preIndex += newIndex;
    break;
  case 14:
    preIndex -= newIndex;
    break;
  case 15:
    preIndex = preIndex.rotl(static_cast<unsigned>(objKey));
    break;
  default:
    preIndex = preIndex ^ objKey;
    break;
  }
}

// Mach-O relocates data pointers with rebase/chained-fixup opcodes whose target
// field cannot carry an arbitrary 64-bit addend (ld64 `writeChainEntry`, see
// komimoe/Arkari#54), and WebAssembly table-index relocations
// (`R_WASM_TABLE_INDEX_I32`/`I64`) have no addend field at all, so any non-zero
// baked-in `ptrtoint(target) + Key` addend is dropped or mislinked there.
// Disable the additive pointer key on Mach-O and WebAssembly so the objects
// array holds plain relocatable pointers.
//
// On < 64-bit ELF/COFF targets (e.g. Win32 i686, ELF32, x32, ARM32), mask Key
// to (PtrBits - 1) bits so it fits as a non-negative signed PtrBits-bit value
// with headroom for section-relative symbol offsets folded into REL/COFF
// 4-byte fixups (`FixedValue = Key + SymOffset < 2^32`). On ARM/Thumb, also
// clear bit 0 so GNU ld.bfd's `(S + A) | T` Thumb relocation preserves the
// Thumb bit across `+ Key` / `- Key`. The index-permutation layers do not use
// this key and remain unaffected either way.
uint64_t pointerEncryptionKeyForModule(const Module &M, uint64_t Key) {
  const Triple &T = M.getTargetTriple();
  if (T.isOSBinFormatMachO() || T.isOSBinFormatWasm())
    return 0;
  unsigned PtrBits = M.getDataLayout().getPointerSizeInBits();
  if (PtrBits < 64) {
    Key = PtrBits > 1 ? (Key & maskTrailingOnes<uint64_t>(PtrBits - 1)) : 0;
    if (T.isARM() || T.isThumb())
      Key &= ~uint64_t(1);
  }
  return Key;
}

// `llvm.ptrauth.sign` is only sound under the arm64e ABI, where the indirect
// branch that consumes the pointer authenticates it. On baseline AArch64
// (Linux, Android, and the default macOS Apple-Silicon target) the signed
// pointer is branched to with a plain `br`/`blr`, which jumps to the signed
// value and crashes. Sign only on arm64e; return -1 (no signing) elsewhere.
int pointerAuthKeyForModule(const Module &M, int ARM64eKey) {
  Triple T(M.getTargetTriple());
  return (T.isAArch64() &&
          T.getSubArch() == Triple::AArch64SubArch_arm64e)
             ? ARM64eKey
             : -1;
}

void createPageTable(const CreatePageTableArgs &args) {
  auto *         IntTy = getPageTableIntTy(*args.M);
  const unsigned BitWidth = IntTy->getBitWidth();

  std::mt19937_64 re(args.RNG->operator()());
  std::shuffle(args.Objects->begin(), args.Objects->end(), re);

  ConstantInt *PtrEncKeyConst = getPageTableConstant(IntTy, args.PtrEncKey);
  std::vector<Constant *> GVObjects;
  for (unsigned i = 0; i < args.Objects->size(); ++i) {
    auto Obj = args.Objects->at(i);
    if (auto *CPA = dyn_cast<ConstantPtrAuth>(Obj))
      Obj = CPA->getPointer();
    auto PtrInt = ConstantExpr::getPtrToInt(Obj, IntTy);
    GVObjects.push_back(
        ConstantExpr::get(Instruction::Add, PtrInt, PtrEncKeyConst));
    args.IndexMap->insert_or_assign(Obj, i);
  }

  {
    auto GVNameObjects(args.GVNamePrefix + "_objects");
    auto ATy = ArrayType::get(IntTy, GVObjects.size());
    auto CA = ConstantArray::get(ATy, ArrayRef(GVObjects));
    auto GV = new GlobalVariable(*args.M, ATy, false,
                                 GlobalValue::LinkageTypes::InternalLinkage,
                                 CA, GVNameObjects);
    GV->addMetadata("noobf", *MDNode::get(args.M->getContext(), {}));
    args.OutPageTable->push_back(GV);
  }

  for (unsigned i = 0; i < args.CountLoop; ++i) {
    std::shuffle(args.Objects->begin(), args.Objects->end(), re);

    std::vector<Constant *> ConstantObjectIndex;
    for (unsigned j = 0; j < args.Objects->size(); ++j) {
      const auto Obj = args.Objects->at(j);
      const auto ObjFullKey = args.ObjectKeys->at(Obj);
      const auto ObjMask = static_cast<uint32_t>(ObjFullKey >> 32);

      APInt preIndex(BitWidth, args.IndexMap->at(Obj));
      for (unsigned k = 0; k < 4; ++k) {
        const auto mask = static_cast<uint8_t>(ObjMask >> (k * 4)) % 16u;
        maskCipher(mask, preIndex, ObjFullKey, j);
      }
      auto toWriteData = ConstantInt::get(IntTy, preIndex);
      ConstantObjectIndex.push_back(toWriteData);
      args.IndexMap->insert_or_assign(Obj, j);
    }

    {

      auto GVNameObjPageTable(
          args.GVNamePrefix + "_page_table_" + std::to_string(i));
      auto IATy = ArrayType::get(IntTy, ConstantObjectIndex.size());
      auto IA = ConstantArray::get(IATy, ArrayRef(ConstantObjectIndex));
      auto GV = new GlobalVariable(*args.M, IATy, true,
                                   GlobalValue::LinkageTypes::InternalLinkage,
                                   IA, GVNameObjPageTable);
      GV->addMetadata("noobf", *MDNode::get(args.M->getContext(), {}));
      args.OutPageTable->push_back(GV);
    }
  }

}

void enhancedPageTable(const CreatePageTableArgs &     args,
                       DenseMap<Constant *, unsigned> *FuncIndexMap) {
  auto *         IntTy = getPageTableIntTy(*args.M);
  const unsigned BitWidth = IntTy->getBitWidth();

  std::mt19937_64 re(args.RNG->operator()());

  for (unsigned i = 0; i < args.CountLoop; ++i) {
    std::shuffle(args.Objects->begin(), args.Objects->end(), re);
    std::vector<Constant *> ConstantObjectIndex;
    for (unsigned j = 0; j < args.Objects->size(); ++j) {
      auto       Obj = args.Objects->at(j);
      const auto ObjFullKey = args.ObjectKeys->at(Obj);
      const auto ObjMask = static_cast<uint32_t>(ObjFullKey >> 32);

      APInt preIndex(BitWidth,
                     FuncIndexMap->find(Obj) == FuncIndexMap->end()
                       ? args.IndexMap->at(Obj)
                       : FuncIndexMap->at(Obj));

      for (unsigned k = 0; k < 2 * args.CountLoop; ++k) {
        const auto mask = static_cast<uint8_t>(ObjMask >> (k * 4)) % 16u;
        maskCipher(mask, preIndex, ObjFullKey, j);
      }
      auto toWriteData = ConstantInt::get(IntTy, preIndex);
      ConstantObjectIndex.push_back(toWriteData);
      FuncIndexMap->insert_or_assign(Obj, j);
    }

    {
      auto GVNameObjPage(
          args.GVNamePrefix + "_enhanced_page_table_" + std::to_string(i));
      auto IATy = ArrayType::get(IntTy, ConstantObjectIndex.size());
      auto IA = ConstantArray::get(IATy, ArrayRef(ConstantObjectIndex));
      auto GV = new GlobalVariable(*args.M, IATy, true,
                                   GlobalValue::LinkageTypes::PrivateLinkage,
                                   IA, GVNameObjPage);
      GV->addMetadata("noobf", *MDNode::get(args.M->getContext(), {}));
      args.OutPageTable->push_back(GV);
    }
  }
}

Value *buildPageTableDecryptIR(const BuildDecryptArgs &args) {
  auto        M = args.Fn->getParent();
  auto &      Ctx = args.Fn->getContext();
  auto *      IntTy = getPageTableIntTy(*M);
  auto        Zero = ConstantInt::getNullValue(IntTy);
  const auto  ModuleMask = static_cast<uint32_t>(args.ModuleKey >> 32);
  const auto  FuncMask = static_cast<uint32_t>(args.FuncKey >> 32);
  IRBuilder<> IRB{args.InsertBefore};

  Value *NextIndex = args.NextIndexValue;
  if (!NextIndex) {
    auto GVInitIndex =
        new GlobalVariable(*M, IntTy, true, GlobalValue::PrivateLinkage,
                           ConstantInt::get(IntTy, args.NextIndex),
                           M->getName() + args.Fn->getName() + "_InitIndex" +
                           std::to_string(args.NextIndex));
    GVInitIndex->addMetadata("noobf", *MDNode::get(Ctx, {}));
    NextIndex = IRB.CreateAlignedLoad(IntTy, GVInitIndex, Align{1}, true);
  }

  auto createDecIndexSwitch = [&IRB, &M](uint8_t mask, Value *NextIndex,
                                         Value * PrevIndex,
                                         Value * ObjKey) ->Value * {
    switch (mask) {
    case 1:
      // preIndex = -preIndex;
      NextIndex = IRB.CreateNeg(NextIndex);
      break;
    case 2:
      // preIndex = preIndex.rotl(ObjKey + j);
      NextIndex = IRB.CreateCall(
          Intrinsic::getOrInsertDeclaration(M, Intrinsic::fshr,
                                            {NextIndex->getType()}),
          {NextIndex, NextIndex, IRB.CreateAdd(ObjKey, PrevIndex)});
      break;
    case 3:
      // preIndex = preIndex.byteSwap();
      NextIndex = IRB.CreateCall(
          Intrinsic::getOrInsertDeclaration(M, Intrinsic::bswap,
                                            {NextIndex->getType()}),
          {NextIndex});
      break;
    case 4:
      // preIndex = ~preIndex;
      NextIndex = IRB.CreateNot(NextIndex);
      break;
    case 5:
      // preIndex = preIndex.rotr(ObjKey - j);
      NextIndex = IRB.CreateCall(
          Intrinsic::getOrInsertDeclaration(M, Intrinsic::fshl,
                                            {NextIndex->getType()}),
          {NextIndex, NextIndex, IRB.CreateSub(ObjKey, PrevIndex)});
      break;
    case 6:
      // preIndex += objKey;
      NextIndex = IRB.CreateSub(NextIndex, ObjKey);
      break;
    case 7:
      // preIndex -= objKey;
      NextIndex = IRB.CreateAdd(NextIndex, ObjKey);
      break;
    case 8: {
      // Self-inverse half-swap XOR: (Hi, Lo) -> (Hi, Hi^Lo)
      auto *   ITy = cast<IntegerType>(NextIndex->getType());
      unsigned Half = ITy->getBitWidth() / 2;
      auto *   HalfShift = ConstantInt::get(ITy, Half);
      auto *   HalfMask = ConstantInt::get(
          ITy, APInt::getLowBitsSet(ITy->getBitWidth(), Half));
      auto *Hi = IRB.CreateAnd(IRB.CreateLShr(NextIndex, HalfShift), HalfMask);
      auto *Lo = IRB.CreateAnd(NextIndex, HalfMask);
      NextIndex = IRB.CreateOr(IRB.CreateShl(Hi, HalfShift),
                               IRB.CreateXor(Hi, Lo));
      break;
    }
    case 9:
      // preIndex ^= (objKey + newIndex);
      NextIndex = IRB.CreateXor(NextIndex, IRB.CreateAdd(ObjKey, PrevIndex));
      break;
    case 10:
      // preIndex ^= ~objKey;
      NextIndex = IRB.CreateXor(NextIndex, IRB.CreateNot(ObjKey));
      break;
    case 11:
      // preIndex ^= (objKey - newIndex);
      NextIndex = IRB.CreateXor(NextIndex, IRB.CreateSub(ObjKey, PrevIndex));
      break;
    case 12:
      // preIndex ^= (objKey * newIndex);
      NextIndex = IRB.CreateXor(NextIndex, IRB.CreateMul(ObjKey, PrevIndex));
      break;
    case 13:
      // preIndex += newIndex;
      NextIndex = IRB.CreateSub(NextIndex, PrevIndex);
      break;
    case 14:
      // preIndex -= newIndex;
      NextIndex = IRB.CreateAdd(NextIndex, PrevIndex);
      break;
    case 15:
      // preIndex = rotl(preIndex, objKey);
      NextIndex = IRB.CreateCall(
          Intrinsic::getOrInsertDeclaration(M, Intrinsic::fshr,
                                            {NextIndex->getType()}),
          {NextIndex, NextIndex, ObjKey});
      break;
    default:
      // preIndex = preIndex ^ ObjKey;
      NextIndex = IRB.CreateXor(NextIndex, ObjKey);
      break;
    }
    return NextIndex;
  };

  if (args.FuncLoopCount && !args.FuncPageTable->empty()) {
    ConstantInt *ConstantFuncKey = getPageTableConstant(IntTy, args.FuncKey);

    for (int i = args.FuncPageTable->size() - 1; i >= 0; --i) {
      auto   TargetPage = args.FuncPageTable->operator[](i);
      auto   PrevIndex = NextIndex;
      Value *GEP = IRB.CreateGEP(
          TargetPage->getValueType(), TargetPage,
          {Zero, NextIndex});
      NextIndex = IRB.CreateLoad(IntTy, GEP);
      SmallVector<uint8_t, 16> maskIndex;
      for (unsigned j = 0; j < 2 * args.FuncLoopCount; ++j) {
        auto mask = static_cast<uint8_t>(FuncMask >> (j * 4)) % 16u;
        maskIndex.push_back(mask);
      }
      for (int j = maskIndex.size() - 1; j >= 0; --j) {
        NextIndex = createDecIndexSwitch(maskIndex[j], NextIndex, PrevIndex,
                                         ConstantFuncKey);
      }
    }
  }

  ConstantInt *ConstantModuleKey = getPageTableConstant(IntTy, args.ModuleKey);

  for (int i = args.ModulePageTable->size() - 1; i >= 0; --i) {
    auto   TargetPage = args.ModulePageTable->operator[](i);
    auto   PrevIndex = NextIndex;
    Value *GEP = IRB.CreateGEP(
        TargetPage->getValueType(), TargetPage,
        {Zero, NextIndex});
    if (i) {
      NextIndex = IRB.CreateLoad(IntTy, GEP);
      SmallVector<uint8_t, 16> maskIndex;
      for (unsigned j = 0; j < 4; ++j) {
        auto mask = static_cast<uint8_t>(ModuleMask >> (j * 4)) % 16u;
        maskIndex.push_back(mask);
      }
      for (int j = maskIndex.size() - 1; j >= 0; --j) {
        NextIndex = createDecIndexSwitch(maskIndex[j], NextIndex, PrevIndex,
                                         ConstantModuleKey);
      }
      continue;
    }
    // Objects array stores encrypted integers: ptrtoint(Obj) + PtrEncKey
    auto EncInt = IRB.CreateLoad(IntTy, GEP);
    Value *DecInt =
        IRB.CreateSub(EncInt, getPageTableConstant(IntTy, args.PtrEncKey));
    Value *DecPtr = IRB.CreateIntToPtr(DecInt, args.LoadTy);
    // Optional PAC pointer signing for AArch64
    if (args.PtrAuthKey >= 0) {
      DecPtr = IRB.CreateCall(
          Intrinsic::getOrInsertDeclaration(M, Intrinsic::ptrauth_sign),
          {DecPtr, ConstantInt::get(Type::getInt32Ty(Ctx), args.PtrAuthKey),
           ConstantInt::get(Type::getInt64Ty(Ctx), args.PtrAuthDisc)});
    }
    return DecPtr;
  }
  llvm_unreachable("BuildDecryptIR unreachable!!!");
}

static APInt encryptConstantAPInt(const APInt &Plain, const APInt &Key,
                                  const APInt *XorKey, unsigned Level) {
  APInt Enc = Plain - Key;
  if (Level && XorKey) {
    Enc ^= *XorKey;
    if (Level > 1)
      Enc ^= (*XorKey + Key);
    if (Level > 2)
      Enc ^= -(*XorKey);
  }
  return Enc;
}

Value *encryptConstant(Constant *plainConstant, Instruction *insertBefore,
                       std::mt19937_64 &rng, unsigned level) {
  LLVMContext &Ctx = insertBefore->getContext();
  Type *OriginValTy = plainConstant->getType();
  if (OriginValTy->isStructTy() || OriginValTy->isArrayTy() ||
      OriginValTy->isPointerTy() || OriginValTy->isScalableTy())
    return plainConstant;

  // DoubleAPFloat::bitcastToAPInt() packs the dominant double in the low
  // 64 bits, which differs from big-endian ppc_fp128 bitcast ordering.
  if (OriginValTy->getScalarType()->isPPC_FP128Ty())
    return plainConstant;

  APInt ElemPlain;
  if (auto *CFP = dyn_cast<ConstantFP>(plainConstant))
    ElemPlain = CFP->getValueAPF().bitcastToAPInt();
  else if (auto *CI = dyn_cast<ConstantInt>(plainConstant))
    ElemPlain = CI->getValue();
  else
    return plainConstant;

  unsigned ElemBits = ElemPlain.getBitWidth();
  if (ElemBits < 8)
    return plainConstant;

  IntegerType *IntElemTy = IntegerType::get(Ctx, ElemBits);
  Constant *Enc = nullptr;
  Constant *Key = nullptr;
  Constant *XorKey = nullptr;

  // Compute encrypted initializers directly in APInt (per lane for fixed
  // vectors) so EncGV never holds an unfolded ConstantExpr that crashes
  // AsmPrinter::lowerConstant().
  if (auto *VecTy = dyn_cast<FixedVectorType>(OriginValTy)) {
    unsigned NumElems = VecTy->getNumElements();
    SmallVector<Constant *, 8> EncElems;
    SmallVector<Constant *, 8> KeyElems;
    SmallVector<Constant *, 8> XorKeyElems;
    EncElems.reserve(NumElems);
    KeyElems.reserve(NumElems);
    if (level)
      XorKeyElems.reserve(NumElems);

    for (unsigned Lane = 0; Lane < NumElems; ++Lane) {
      APInt LaneKey = getRandomAPIntStd(ElemBits, rng);
      APInt LaneXorKey;
      const APInt *LaneXorPtr = nullptr;
      if (level) {
        LaneXorKey = getRandomAPIntStd(ElemBits, rng);
        LaneXorPtr = &LaneXorKey;
        XorKeyElems.push_back(ConstantInt::get(IntElemTy, LaneXorKey));
      }
      APInt LaneEnc =
          encryptConstantAPInt(ElemPlain, LaneKey, LaneXorPtr, level);
      EncElems.push_back(ConstantInt::get(IntElemTy, LaneEnc));
      KeyElems.push_back(ConstantInt::get(IntElemTy, LaneKey));
    }

    Enc = ConstantVector::get(EncElems);
    Key = ConstantVector::get(KeyElems);
    if (level)
      XorKey = ConstantVector::get(XorKeyElems);
  } else {
    APInt APKey = getRandomAPIntStd(ElemBits, rng);
    APInt APXorKey;
    const APInt *APXorPtr = nullptr;
    if (level) {
      APXorKey = getRandomAPIntStd(ElemBits, rng);
      APXorPtr = &APXorKey;
      XorKey = ConstantInt::get(IntElemTy, APXorKey);
    }
    APInt EncAP = encryptConstantAPInt(ElemPlain, APKey, APXorPtr, level);
    Enc = ConstantInt::get(IntElemTy, EncAP);
    Key = ConstantInt::get(IntElemTy, APKey);
  }

  auto *EncGV = new GlobalVariable(*insertBefore->getModule(), Enc->getType(),
                                   /*isConstant=*/true,
                                   GlobalValue::InternalLinkage, Enc);
  EncGV->addMetadata("noobf", *MDNode::get(Ctx, {}));
  IRBuilder<NoFolder> IRB(insertBefore);
  Value *Load = IRB.CreateLoad(Enc->getType(), EncGV, /*isVolatile=*/true);
  if (level) {
    if (level > 2)
      Load = IRB.CreateXor(Load, IRB.CreateNeg(XorKey));
    if (level > 1)
      Load = IRB.CreateXor(Load, IRB.CreateAdd(XorKey, Key));
    Load = IRB.CreateXor(Load, XorKey);
  }
  Load = IRB.CreateAdd(Load, Key);
  return IRB.CreateBitCast(Load, OriginValTy);
}

APInt getRandomAPIntStd(unsigned BitWidth, std::mt19937_64 &RNG) {
  if (BitWidth == 0)
    return APInt(1, 0);
  unsigned              NumWords = APInt::getNumWords(BitWidth);
  std::vector<uint64_t> Words;
  Words.reserve(NumWords);
  for (unsigned i = 0; i < NumWords; ++i) {
    Words.push_back(RNG());
  }
  APInt    Result(BitWidth, Words);
  unsigned BitsInLastWord = BitWidth % 64;
  if (BitsInLastWord != 0) {
    uint64_t Mask = (1ULL << BitsInLastWord) - 1;
    APInt    MaskAPInt(BitWidth, Mask);
    Result &= MaskAPInt;
  }
  return Result;
}
}