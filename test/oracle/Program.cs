// Gold-standard oracle: dumps the node stream of .NET's XmlSqlBinaryReader with SqlXml.CreateReader's settings.
// The reader is constructed directly: CreateSqlReader would hand input without the DF FF signature to the text parser.
// Usage: dotnet oracle.dll FILE.bin... (writes FILE.txt next to each input). Local time is pinned to UTC.
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Text;
using System.Xml;

static class Program
{
    const string XmlnsUri = "http://www.w3.org/2000/xmlns/";

    static string Esc(string s)
    {
        return s.Replace("\\", "\\\\").Replace("\t", "\\t").Replace("\n", "\\n").Replace("\r", "\\r");
    }

    static string ElementBlock(XmlReader r)
    {
        StringBuilder b = new StringBuilder();
        b.Append("S\t").Append(r.Depth).Append('\t').Append(Esc(r.Prefix)).Append('\t').Append(Esc(r.LocalName)).Append('\t')
            .Append(Esc(r.NamespaceURI)).Append('\t').Append(r.IsEmptyElement ? "1" : "0").Append('\n');
        SortedSet<string> prefixes = new SortedSet<string>(StringComparer.Ordinal) { r.Prefix };
        if (r.MoveToFirstAttribute())
        {
            do
            {
                b.Append("A\t").Append(Esc(r.Prefix)).Append('\t').Append(Esc(r.LocalName)).Append('\t').Append(Esc(r.NamespaceURI))
                    .Append('\t').Append(Esc(r.Value)).Append('\n');
                if (r.NamespaceURI == XmlnsUri)
                {
                    prefixes.Add(r.LocalName == "xmlns" ? "" : r.LocalName);
                }
                else if (r.Prefix.Length != 0)
                {
                    prefixes.Add(r.Prefix);
                }
            } while (r.MoveToNextAttribute());
            r.MoveToElement();
        }
        foreach (string p in prefixes)
        {
            b.Append("N\t").Append(Esc(p)).Append('\t').Append(r.LookupNamespace(p) is string uri ? Esc(uri) : "\\N").Append('\n');
        }
        return b.ToString();
    }

    static string TextBlock(XmlReader r, MethodInfo valueAsDateTime)
    {
        StringBuilder b = new StringBuilder();
        b.Append(r.NodeType == XmlNodeType.Text ? "T\t" : "W\t").Append(r.Depth).Append('\t').Append(Esc(r.Value));
        if (r.ValueType == typeof(DateTime))
        {
            string ticks;
            try
            {
                ticks = ((DateTime)valueAsDateTime.Invoke(r, null)!).Ticks.ToString();
            }
            catch (TargetInvocationException)
            {
                ticks = "!";
            }
            b.Append('\t').Append(ticks);
        }
        return b.Append('\n').ToString();
    }

    static string Dump(byte[] bytes)
    {
        StringBuilder sb = new StringBuilder();
        try
        {
            Type type = typeof(XmlReader).Assembly.GetType("System.Xml.XmlSqlBinaryReader", true)!;
            XmlReaderSettings settings = new XmlReaderSettings { ConformanceLevel = ConformanceLevel.Fragment };
            object?[] ctorArgs = { new MemoryStream(bytes), null, 0, string.Empty, false, settings };
            using XmlReader r = (XmlReader)Activator.CreateInstance(type, BindingFlags.Public | BindingFlags.Instance, null, ctorArgs, null)!;
            MethodInfo valueAsDateTime = type.GetMethod("ValueAsDateTime", BindingFlags.NonPublic | BindingFlags.Instance)!;
            while (r.Read())
            {
                switch (r.NodeType)
                {
                    case XmlNodeType.XmlDeclaration:
                        break;
                    case XmlNodeType.Element:
                        sb.Append(ElementBlock(r));
                        break;
                    case XmlNodeType.EndElement:
                        sb.Append("E\t").Append(r.Depth).Append('\n');
                        break;
                    case XmlNodeType.Text:
                    case XmlNodeType.Whitespace:
                    case XmlNodeType.SignificantWhitespace:
                        sb.Append(TextBlock(r, valueAsDateTime));
                        break;
                    case XmlNodeType.CDATA:
                        sb.Append("C\t").Append(r.Depth).Append('\n');
                        break;
                    case XmlNodeType.Comment:
                    case XmlNodeType.ProcessingInstruction:
                        sb.Append("O\t").Append(r.Depth).Append('\n');
                        break;
                    default:
                        sb.Append("?\t").Append(r.NodeType).Append('\n');
                        break;
                }
            }
        }
        catch (Exception)
        {
            sb.Append("#error\n");
        }
        return sb.ToString();
    }

    // .NET converts xsd:date values to local time. TZ=UTC sets that on Linux and macOS, but .NET on Windows ignores TZ,
    // so pin TimeZoneInfo.Local to UTC directly.
    static void ForceUtcLocalTime()
    {
        const BindingFlags flags = BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Instance;
        object cache = typeof(TimeZoneInfo).GetField("s_cachedData", flags)!.GetValue(null)!;
        cache.GetType().GetField("_localTimeZone", flags)!.SetValue(cache, TimeZoneInfo.Utc);
        if (TimeZoneInfo.Local != TimeZoneInfo.Utc)
        {
            throw new InvalidOperationException("could not set the local time zone to UTC");
        }
    }

    static int Main(string[] args)
    {
        ForceUtcLocalTime();
        UTF8Encoding utf8 = new UTF8Encoding(false);
        foreach (string path in args)
        {
            File.WriteAllText(Path.ChangeExtension(path, ".txt"), Dump(File.ReadAllBytes(path)), utf8);
        }
        return 0;
    }
}
