using Ryujinx.Graphics.Shader.Decoders;
using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using Ryujinx.Graphics.Shader.Translation;

using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

namespace Ryujinx.Graphics.Shader.Totk
{
    /// <summary>
    /// A stage in which the host has no groups, told as a group size of 1: Metal gives a vertex shader no lane number, and
    /// a program that reads one is not built at all. Every vertex is then a group of its own, in lane 0. TotK has a vertex
    /// shader that adds the number of vertices of its group to a counter, once a group; this way each vertex adds 1.
    /// </summary>
    static class OneLane
    {
        public static bool Applies(int subgroupSize)
        {
            return subgroupSize == 1;
        }

        public static Operand LaneId()
        {
            return Const(0);
        }

        /// <summary>The lanes equal to, before or after lane 0, out of Maxwell's 32.</summary>
        public static Operand Mask(IoVariable ioVariable)
        {
            return ioVariable switch
            {
                IoVariable.SubgroupEqMask or IoVariable.SubgroupLeMask => Const(1),
                IoVariable.SubgroupGeMask => Const(-1),
                IoVariable.SubgroupGtMask => Const(-2),
                _ => Const(0),
            };
        }

        public static Operand Ballot(EmitterContext context, Operand pred)
        {
            return context.ConditionalSelect(pred, Const(1), Const(0));
        }

        /// <summary>One lane agrees with itself. Null for a mode that does not exist.</summary>
        public static Operand Vote(VoteMode voteMode, Operand pred)
        {
            return voteMode switch
            {
                VoteMode.All or VoteMode.Any => pred,
                VoteMode.Eq => Const(IrConsts.True),
                _ => null,
            };
        }
    }
}
